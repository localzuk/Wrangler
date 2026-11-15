#!/bin/sh
# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

# Rebuild po/wrangler.pot from every i18n call in the C++ and QML sources, and merge it into each language.
set -eu
cd "$(dirname "$0")/.."
find src -name "*.cpp" -o -name "*.h" -o -name "*.qml" | sort > po/.files
xgettext --from-code=UTF-8 -C -kde -ci18n -ki18n:1 -ki18nc:1c,2 -ki18np:1,2 -ki18ncp:1c,2,3 \
    -ktr:1 -ktr2i18n:1 -kQT_TRANSLATE_NOOP:2 -kI18N_NOOP:1 -kI18N_NOOP2:1c,2 -kaliasLocale \
    --add-comments=i18n --msgid-bugs-address="https://github.com/localzuk/Wrangler/issues" \
    --package-name=wrangler --copyright-holder="Tony Ayre <me@tonyayre.net>" -o po/wrangler.pot -f po/.files
rm -f po/.files
# A proper header for the template (xgettext leaves placeholders).
sed -i -e '1s/.*/# Wrangler translation template./' \
    -e '2s/.*/# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>/' \
    -e '3s/.*/# SPDX-License-Identifier: GPL-3.0-or-later/' \
    -e '4d' po/wrangler.pot
for po in po/*/wrangler.po; do
    [ -e "$po" ] && msgmerge --quiet --update --backup=none "$po" po/wrangler.pot
done
echo "po/wrangler.pot: $(grep -c '^msgid ' po/wrangler.pot) messages"
