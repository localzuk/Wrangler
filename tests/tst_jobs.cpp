// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "jobs/KAuthJob.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
// Finishes only when the test says so.
class ManualJob : public Job
{
  public:
    explicit ManualJob(bool *started = nullptr) : m_started(started) {}
    void start() override
    {
        if (m_started) {
            *m_started = true;
        }
        log(QStringLiteral("started"));
    }
    void cancel() override
    {
        Job::cancel();
        finish({false, tr("Cancelled")});
    }
    void done(bool ok, const QString &summary = QStringLiteral("ok")) { finish({ok, summary}); }

  private:
    bool *m_started;
};
} // namespace

class JobsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void whatAJobIsDoingReachesThePageAndClearsWhenItEnds()
    {
        JobQueue q;
        ManualJob *job = nullptr;
        const int id = q.enqueue(QStringLiteral("download"), Source::Native, [&] { return job = new ManualJob; });
        QTRY_VERIFY(job);
        QVERIFY(q.job(id).value(QStringLiteral("status")).toMap().isEmpty());
        QSignalSpy changed(&q, &JobQueue::jobChanged);
        job->reportStatus({{QStringLiteral("phase"), QStringLiteral("download")},
                           {QStringLiteral("done"), 400.0},
                           {QStringLiteral("total"), 1000.0},
                           {QStringLiteral("rate"), 50.0},
                           {QStringLiteral("percent"), 40}});
        QTRY_VERIFY(!q.job(id).value(QStringLiteral("status")).toMap().isEmpty());
        const QVariantMap st = q.job(id).value(QStringLiteral("status")).toMap();
        QCOMPARE(st.value(QStringLiteral("done")).toDouble(), 400.0);
        QCOMPARE(st.value(QStringLiteral("percent")).toInt(), 40);
        QVERIFY(changed.count() > 0); // the page is told, so the bar moves
        QVERIFY(q.job(id).value(QStringLiteral("startedMs")).toDouble() > 0);

        job->done(true);
        QTRY_COMPARE(q.stateOf(id), JobQueue::Succeeded);
        QVERIFY(q.job(id).value(QStringLiteral("status")).toMap().isEmpty()); // not "downloading" any more
    }

    void aSequenceShowsItsCurrentStepsStatus()
    {
        JobQueue q;
        QList<SequenceJob::Step> steps;
        steps.append({QStringLiteral("only step"), [] {
                          auto *j = new ManualJob;
                          QTimer::singleShot(0, j, [j] {
                              j->reportStatus({{QStringLiteral("text"), QStringLiteral("Downloading mesa")}});
                              QTimer::singleShot(50, j, [j] { j->done(true); });
                          });
                          return j;
                      }});
        QSignalSpy seen(&q, &JobQueue::jobChanged);
        const int id = q.enqueue(QStringLiteral("seq"), Source::Native, [steps] { return new SequenceJob(steps); });
        bool sawText = false;
        for (int i = 0; i < 100 && !sawText; ++i) {
            QTest::qWait(20);
            sawText = q.job(id).value(QStringLiteral("status")).toMap().value(QStringLiteral("text")).toString() ==
                      QStringLiteral("Downloading mesa");
        }
        QVERIFY(sawText);
        QTRY_COMPARE(q.stateOf(id), JobQueue::Succeeded);
    }

    void aStepThatIsNotRequiredMayFailWithoutStoppingTheRest()
    {
        JobQueue q;
        QStringList ran;
        auto step = [&ran](const QString &name, bool ok, bool required) -> SequenceJob::Step {
            return {name,
                    [&ran, name, ok] {
                        ran << name;
                        auto *j = new ManualJob;
                        QTimer::singleShot(0, j, [j, ok] { j->done(ok); });
                        return j;
                    },
                    required};
        };
        // An optional step fails: the rest still run, and the task says it did not all finish.
        const QList<SequenceJob::Step> steps{step(QStringLiteral("a"), false, false),
                                             step(QStringLiteral("b"), true, true)};
        const int id = q.enqueue(QStringLiteral("seq"), Source::Native, [steps] { return new SequenceJob(steps); });
        QTRY_COMPARE(q.stateOf(id), JobQueue::Failed);
        QCOMPARE(ran, (QStringList{QStringLiteral("a"), QStringLiteral("b")}));

        // A required step fails: what follows never runs.
        ran.clear();
        const QList<SequenceJob::Step> strict{step(QStringLiteral("c"), false, true),
                                              step(QStringLiteral("d"), true, true)};
        const int id2 = q.enqueue(QStringLiteral("seq2"), Source::Native, [strict] { return new SequenceJob(strict); });
        QTRY_COMPARE(q.stateOf(id2), JobQueue::Failed);
        QCOMPARE(ran, QStringList{QStringLiteral("c")});
    }

    void speedIsSmoothedAndTimeLeftFollowsFromIt()
    {
        RateTracker r;
        QCOMPARE(r.update(0), 0.0); // the first sample has nothing to compare with
        QTest::qWait(700);
        const double rate = r.update(7'000'000); // about 10 MB/s
        QVERIFY2(rate > 7'000'000 && rate < 13'000'000, qPrintable(QString::number(rate)));
        QCOMPARE(r.update(7'000'001), rate); // asked again at once: unchanged, not noisy
        QCOMPARE(RateTracker::secondsLeft(10'000'000, 10'000'000.0), qint64(2));
        QCOMPARE(RateTracker::secondsLeft(100, 0.0), qint64(-1)); // speed unknown: no guess
    }

    void jobsRunOneAtATimePerPackageManagerButInParallelAcrossThem()
    {
        JobQueue q;
        bool a = false, b = false, c = false, d = false;
        ManualJob *ja = nullptr, *jb = nullptr, *jc = nullptr, *jd = nullptr;
        q.enqueue(QStringLiteral("pacman 1"), Source::Native, [&] { return ja = new ManualJob(&a); });
        q.enqueue(QStringLiteral("pacman 2"), Source::Native, [&] { return jb = new ManualJob(&b); });
        q.enqueue(QStringLiteral("aur shares pacman's lock"), Source::Aur, [&] { return jc = new ManualJob(&c); });
        q.enqueue(QStringLiteral("flatpak"), Source::Flatpak, [&] { return jd = new ManualJob(&d); });

        QVERIFY(a && d);   // different managers: both run
        QVERIFY(!b && !c); // pacman is busy: the others wait their turn
        QCOMPARE(q.activeCount(), 4);

        QSignalSpy finished(&q, &JobQueue::jobFinished);
        ja->done(true);
        QTRY_VERIFY(b); // next pacman job starts once the first one ends
        QVERIFY(!c);
        jb->done(true);
        QTRY_VERIFY(c);
        jc->done(false, QStringLiteral("boom"));
        jd->done(true);
        QTRY_COMPARE(finished.count(), 4);
        QCOMPARE(q.activeCount(), 0);
        QCOMPARE(finished.at(2).at(1).toBool(), false);
        QCOMPARE(finished.at(2).at(3).toString(), QStringLiteral("boom"));
    }

    void aJobCanWaitForAnotherManagersJobToEnd()
    {
        // Two password prompts at the same time leave one unanswered, so one job waits for the other even though they
        // are different package managers.
        JobQueue q;
        bool snap = false, pacman = false;
        ManualJob *js = nullptr, *jp = nullptr;
        const int first = q.enqueue(QStringLiteral("snap"), Source::Snap, [&] { return js = new ManualJob(&snap); });
        q.enqueue(QStringLiteral("pacman"), Source::Native, [&] { return jp = new ManualJob(&pacman); }, {}, first);
        QVERIFY(snap);
        QVERIFY(!pacman); // waits, though pacman itself is idle
        QCOMPARE(q.stateOf(2), JobQueue::Queued);
        js->done(false, QStringLiteral("snap failed")); // a failure does not hold the rest back
        QTRY_VERIFY(pacman);
        jp->done(true);
        QTRY_COMPARE(q.activeCount(), 0);
    }

    void aJobWaitingForACancelledOneStartsAnyway()
    {
        JobQueue q;
        bool blocker = false, waiter = false, behind = false;
        ManualJob *jb = nullptr, *jw = nullptr;
        // "behind" queues for the pacman lock while "blocker" holds it; it is the one cancelled.
        q.enqueue(QStringLiteral("blocker"), Source::Native, [&] { return jb = new ManualJob(&blocker); });
        const int queuedBehind = q.enqueue(QStringLiteral("behind"), Source::Native, [&] {
            behind = true;
            return new ManualJob(&behind);
        });
        q.enqueue(
            QStringLiteral("waiter"), Source::Flatpak, [&] { return jw = new ManualJob(&waiter); }, {}, queuedBehind);
        QVERIFY(blocker);
        QVERIFY(!waiter);
        q.cancel(queuedBehind); // it never ran; the waiter must not wait for it for ever
        QTRY_VERIFY(waiter);
        jw->done(true);
        jb->done(true);
        QTRY_COMPARE(q.activeCount(), 0);
    }

    void recordsAreKeptInAPersistentLog()
    {
        QTemporaryDir dir;
        const QString log = dir.filePath(QStringLiteral("jobs.jsonl"));
        int firstId = 0;
        {
            JobQueue q;
            q.setLogFile(log);
            QStringList notified;
            q.setNotifier([&](const QString &title, bool ok, const QString &) {
                notified << title + (ok ? QStringLiteral(": ok") : QStringLiteral(": failed"));
            });
            ManualJob *j = nullptr;
            firstId = q.enqueue(QStringLiteral("remove things"), Source::Native, [&] { return j = new ManualJob; },
                                {QStringLiteral("pacman -R things")});
            j->done(true, QStringLiteral("Removed 3 packages"));
            QTRY_COMPARE(q.stateOf(firstId), JobQueue::Succeeded);
            QCOMPARE(notified, QStringList{QStringLiteral("remove things: ok")});
            QVERIFY(q.logOf(firstId).contains(QStringLiteral("started")));
            // The Activity view shows the equivalent command above the output.
            QVERIFY(q.data(q.index(0), JobQueue::LogRole).toString().contains(QStringLiteral("pacman -R things")));
        }
        // A new session sees the history and keeps counting from where it left off.
        JobQueue again;
        again.setLogFile(log);
        QCOMPARE(again.rowCount(), 1);
        QCOMPARE(again.data(again.index(0), JobQueue::TitleRole).toString(), QStringLiteral("remove things"));
        QCOMPARE(again.data(again.index(0), JobQueue::SummaryRole).toString(), QStringLiteral("Removed 3 packages"));
        QCOMPARE(again.data(again.index(0), JobQueue::StateRole).toInt(), int(JobQueue::Succeeded));
        ManualJob *j2 = nullptr;
        const int next = again.enqueue(QStringLiteral("later"), Source::Flatpak, [&] { return j2 = new ManualJob; });
        QVERIFY(next > firstId);
        j2->done(true);
        QTRY_COMPARE(again.stateOf(next), JobQueue::Succeeded);
        again.clearFinished();
        QCOMPARE(again.rowCount(), 0);
    }

    void theLogFileIsTrimmedToWhatIsKept()
    {
        QTemporaryDir dir;
        const QString log = dir.filePath(QStringLiteral("jobs.jsonl"));
        QFile f(log);
        QVERIFY(f.open(QIODevice::WriteOnly));
        for (int i = 1; i <= 250; ++i) {
            f.write(QStringLiteral("{\"id\":%1,\"title\":\"job %1\",\"state\":2}\n").arg(i).toUtf8());
        }
        f.close();
        JobQueue q;
        q.setLogFile(log);
        QCOMPARE(q.rowCount(), 200);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = f.readAll().split('\n');
        f.close();
        QCOMPARE(lines.size() - 1, 200); // the trailing newline leaves one empty piece
        QVERIFY(lines.first().contains("\"job 51\""));
    }

    void aQueuedJobCanBeCancelledAndNeverStarts()
    {
        JobQueue q;
        QSignalSpy finished(&q, &JobQueue::jobFinished);
        bool started2 = false;
        ManualJob *first = nullptr;
        q.enqueue(QStringLiteral("one"), Source::Native, [&] { return first = new ManualJob; });
        const int second = q.enqueue(QStringLiteral("two"), Source::Native, [&] { return new ManualJob(&started2); });
        q.cancel(second);
        QCOMPARE(q.stateOf(second), JobQueue::Cancelled);
        QCOMPARE(finished.count(), 1); // listeners hear that it ended
        QCOMPARE(finished.first().at(0).toInt(), second);
        first->done(true);
        QTRY_COMPARE(q.activeCount(), 0);
        QVERIFY(!started2);
    }

    void aRunningFunctionJobCanBeCancelledAndShowsAsCancelled()
    {
        JobQueue q;
        std::atomic_bool handlerRan{false};
        const int id = q.enqueue(QStringLiteral("long"), Source::Flatpak, [&handlerRan] {
            return new FunctionJob([&handlerRan](Job &job) {
                std::atomic_bool stop{false};
                job.setCancelHandler([&] {
                    handlerRan = true;
                    stop = true;
                });
                for (int i = 0; i < 1000 && !stop; ++i) {
                    QThread::msleep(10);
                }
                job.setCancelHandler({});
                return JobOutcome{false, QStringLiteral("stopped")};
            });
        });
        QTRY_COMPARE(q.stateOf(id), JobQueue::Running);
        q.cancel(id);
        QTRY_COMPARE_WITH_TIMEOUT(q.stateOf(id), JobQueue::Cancelled, 5000);
        QVERIFY(handlerRan);
        QCOMPARE(q.activeCount(), 0);
    }

    void deletingAFunctionJobWaitsForItsWork()
    {
        std::atomic_bool finished{false};
        auto *job = new FunctionJob([&finished](Job &j) {
            for (int i = 0; i < 300 && !j.cancelRequested(); ++i) {
                QThread::msleep(10);
            }
            finished = true;
            return JobOutcome{true, QString()};
        });
        job->start();
        QThread::msleep(50);
        delete job; // asks it to stop, then waits instead of leaving it with a dangling job
        QVERIFY(finished);
    }

    void aFactoryThatFailsEndsTheJobInsteadOfBlockingTheQueue()
    {
        JobQueue q;
        QSignalSpy finished(&q, &JobQueue::jobFinished);
        const int id = q.enqueue(QStringLiteral("broken"), Source::Native, [] { return static_cast<Job *>(nullptr); });
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(q.stateOf(id), JobQueue::Failed);
        bool ran = false;
        q.enqueue(QStringLiteral("next"), Source::Native, [&] {
            ran = true;
            return new DryRunJob({QStringLiteral("echo")});
        });
        QTRY_VERIFY(ran);
    }

    void dryRunNeverChangesAnything()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("victim")}}));
        Executors ex(Executors::DryRun);
        JobQueue q;
        const int id = q.enqueue(QStringLiteral("dry removal"), Source::Native,
                                 [&] { return ex.removePackages({QStringLiteral("victim")}, true); });
        QTRY_COMPARE(q.stateOf(id), JobQueue::Succeeded);
        QVERIFY(s.installed(QStringLiteral("victim")));
        QVERIFY(QFile::exists(s.file(QStringLiteral("usr/bin/victim"))));
        const QStringList log = q.logOf(id);
        QVERIFY(log.join(QLatin1Char('\n')).contains(QStringLiteral("pacman -Rn -- victim")));

        // The other managers describe their commands the same way.
        QList<FlatpakRefId> refs{FlatpakRefId::fromItemId(QStringLiteral("runtime/org.x.Platform/x86_64/1@system"))};
        Job *fj = ex.removeFlatpaks(refs);
        QStringList flog;
        connect(fj, &Job::logLine, this, [&](const QString &l) { flog << l; });
        fj->start();
        QTRY_VERIFY(fj->isFinished());
        QVERIFY(flog.join(QLatin1Char('\n'))
                    .contains(QStringLiteral("flatpak uninstall --system -y runtime/org.x.Platform/x86_64/1")));
        delete fj;
        Job *sj = ex.removeSnaps({{QStringLiteral("core18"), {}}, {QStringLiteral("firefox"), QStringLiteral("5")}});
        QStringList slog;
        connect(sj, &Job::logLine, this, [&](const QString &l) { slog << l; });
        sj->start();
        QTRY_VERIFY(sj->isFinished());
        QVERIFY(slog.join(QLatin1Char('\n')).contains(QStringLiteral("snap remove --revision=5 firefox")));
        delete sj;
    }

    void directModeRemovesInTheScratchRootThroughTheQueue()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app")}, {QStringLiteral("keeper")}}));
        Executors ex(Executors::Direct);
        ex.setAlpmContext(s.ctx);
        JobQueue q;
        const int id = q.enqueue(QStringLiteral("real removal in scratch"), Source::Native,
                                 [&] { return ex.removePackages({QStringLiteral("app")}, false); });
        QTRY_COMPARE_WITH_TIMEOUT(q.stateOf(id), JobQueue::Succeeded, 10000);
        QVERIFY(!s.installed(QStringLiteral("app")));
        QVERIFY(s.installed(QStringLiteral("keeper")));

        // A refused removal fails the job and says why.
        const int bad = q.enqueue(QStringLiteral("refused"), Source::Native,
                                  [&] { return ex.removePackages({QStringLiteral("glibc")}, false); });
        QTRY_COMPARE_WITH_TIMEOUT(q.stateOf(bad), JobQueue::Failed, 10000);
        QVERIFY(q.data(q.index(1), JobQueue::SummaryRole).toString().contains(QStringLiteral("HoldPkg")));
    }

    void withoutTheHelperRealModeFailsCleanlyAndChangesNothing()
    {
        if (KAuthJob::helperInstalled()) {
            QSKIP("the Wrangler helper is installed here; not exercising the real path from a test");
        }
        Executors ex(Executors::Real);
        JobQueue q;
        const int id = q.enqueue(QStringLiteral("needs helper"), Source::Native,
                                 [&] { return ex.removePackages({QStringLiteral("anything")}, false); });
        QTRY_COMPARE(q.stateOf(id), JobQueue::Failed);
        QVERIFY(q.data(q.index(0), JobQueue::SummaryRole).toString().contains(QStringLiteral("helper")));
    }
};

QTEST_GUILESS_MAIN(JobsTest)
#include "tst_jobs.moc"
