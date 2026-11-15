<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Translations

Wrangler uses KDE's KI18n. User-visible text in QML and in the app goes through `i18n()`.

- `po/wrangler.pot` is the template. Rebuild it with `po/extract-messages.sh` (needs `gettext`); the script also
  merges the new template into every `po/<lang>/wrangler.po`.
- To add a language, copy the template to `po/<lang>/wrangler.po` and translate it. CMake compiles and installs every
  catalogue it finds (`ki18n_install(po)`), so nothing else needs editing.

Strings in `src/core` use `QObject::tr()`. The app installs `CoreTranslator`, which reads the same `wrangler.mo`
catalogue, so they are translated like `i18n()` strings. Qt-style `%1` arguments work. Plural forms (`%n`) are not
translated yet, and the root-run KAuth helper (`src/helper`) stays English.
