// SPDX-License-Identifier: GPL-2.0-only
//
// Guards contents/config/main.xml, the applet's KConfig schema. Plasma loads
// it through KConfigLoader, whose ConfigLoaderHandler::parse() stops at the
// first QXmlStreamReader error and returns false WITHOUT logging anything.
// Every <entry> after the error then silently ceases to exist: the applet
// reads undefined for those keys, the config dialog initialises their cfg_
// properties to 0/false/"" and writes those back on Save, and nothing in
// qmllint or the QML test suite notices because neither of them opens this
// file. A stray "--" inside an XML comment shipped exactly that way once
// (v0.4.0's first cut), taking every panel* key with it.
//
// The parse below mirrors ConfigLoaderHandler::parse() -- same reader, same
// loop shape -- so what passes here is what plasmashell will see.

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QTest>
#include <QXmlStreamReader>
#include <algorithm>

namespace {

const QString packageDir = QStringLiteral(PLASMOID_PACKAGE_DIR);
const QRegularExpression qmlConfigRead(
    QStringLiteral("\\b(?:Plasmoid\\.configuration|appletConfig)\\.([A-Za-z_][A-Za-z0-9_]*)"));

QString schemaPath()
{
    return packageDir + QStringLiteral("/contents/config/main.xml");
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

// Names of every <entry> the reader gets to before it stops. Error details
// come back through the out-parameters so the assertion can quote them.
QStringList parsedEntryNames(const QByteArray &xml, bool *hadError, QString *errorText, qint64 *errorLine)
{
    QStringList names;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.hasError()) {
            break;
        }
        if (reader.isStartElement() && reader.name() == QLatin1String("entry")) {
            names << reader.attributes().value(QLatin1String("name")).toString();
        }
    }
    *hadError = reader.hasError();
    *errorText = reader.errorString();
    *errorLine = reader.lineNumber();
    return names;
}

struct SchemaEntry {
    QString type;
    QString defaultValue;
};

QHash<QString, SchemaEntry> parsedEntries(const QByteArray &xml)
{
    QHash<QString, SchemaEntry> entries;
    QXmlStreamReader reader(xml);
    QString current;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement()) {
            continue;
        }
        if (reader.name() == QLatin1String("entry")) {
            current = reader.attributes().value(QLatin1String("name")).toString();
            entries.insert(current, {reader.attributes().value(QLatin1String("type")).toString(), QString()});
        } else if (reader.name() == QLatin1String("default") && !current.isEmpty()) {
            entries[current].defaultValue = reader.readElementText();
        }
    }
    return entries;
}

// The text of each element inside the <entry> named `name` -- <default>,
// <min>, <max> -- by element name, or nothing when there is no such entry.
QHash<QString, QString> entryElements(const QByteArray &xml, const QString &name)
{
    QHash<QString, QString> elements;
    QXmlStreamReader reader(xml);
    bool inside = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QLatin1String("entry")) {
            inside = reader.attributes().value(QLatin1String("name")) == name;
        } else if (reader.isEndElement() && reader.name() == QLatin1String("entry")) {
            inside = false;
        } else if (inside && reader.isStartElement()) {
            const QString element = reader.name().toString();
            elements.insert(element, reader.readElementText());
        }
    }
    return elements;
}

// One row of ThemePolicy.js's darkDefaults table: a suffix of one form
// factor and its dark key's default, unquoted.
struct ThemedKey {
    QString form;
    QString suffix;
    QString defaultValue;
};

// The darkDefaults table, read line by line between its marker comments --
// the layout ThemePolicy.js promises to keep. Empty when the markers are gone.
QList<ThemedKey> themeTable()
{
    const QString policy = QString::fromUtf8(readAll(packageDir + QStringLiteral("/contents/ui/ThemePolicy.js")));
    const qsizetype begin = policy.indexOf(QStringLiteral("// BEGIN darkDefaults"));
    const qsizetype end = policy.indexOf(QStringLiteral("// END darkDefaults"));
    if (begin < 0 || end <= begin) {
        return {};
    }

    const QRegularExpression formLine(QStringLiteral("^ {4}(desktop|panel): \\{$"));
    const QRegularExpression suffixLine(QStringLiteral("^ {8}([A-Za-z]+): (.+),$"));
    QList<ThemedKey> table;
    QString form;
    const QStringList lines = policy.mid(begin, end - begin).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (const auto match = formLine.match(line); match.hasMatch()) {
            form = match.captured(1);
            continue;
        }
        const auto match = suffixLine.match(line);
        if (!match.hasMatch() || form.isEmpty()) {
            continue;
        }
        QString value = match.captured(2);
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'))) {
            value = value.mid(1, value.size() - 2);
        }
        table.append({form, match.captured(1), value});
    }
    return table;
}

// The `{ ... }` block whose opening brace is at `open`, braces included, or
// empty when it never closes. Plain counting, which a brace inside a string
// or comment would throw off -- main.qml has none, and one would make the
// test that reads the block fail rather than pass.
QString braceBlock(const QString &text, qsizetype open)
{
    int depth = 0;
    for (qsizetype i = open; i >= 0 && i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('{')) {
            ++depth;
        } else if (text.at(i) == QLatin1Char('}') && --depth == 0) {
            return text.mid(open, i - open + 1);
        }
    }
    return {};
}

// `line` without its `//` comment, if it has one outside a "..." or '...'
// string literal, so that a key named in a comment is not read as code.
QString withoutLineComment(const QString &line)
{
    QChar quote;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (!quote.isNull()) {
            if (c == QLatin1Char('\\')) {
                ++i;
            } else if (c == quote) {
                quote = QChar();
            }
        } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            quote = c;
        } else if (c == QLatin1Char('/') && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('/')) {
            return line.left(i);
        }
    }
    return line;
}

// `text` with withoutLineComment() applied to each of its lines.
QString withoutComments(const QString &text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        line = withoutLineComment(line);
    }
    return lines.join(QLatin1Char('\n'));
}

// The bindings directly inside a `{ ... }` block of main.qml's, `indent`
// spaces in (eight: one level into a block of the root's), by property
// name: each runs from its `name:` line up to the next one, continuation
// lines included. Comments are left out, whole line or trailing, through
// withoutComments(), so that one naming a key cannot count as reading it.
QHash<QString, QString> bindingsOf(const QString &block, int indent = 8)
{
    const QRegularExpression bindingLine(QStringLiteral("^ {%1}([A-Za-z_][A-Za-z0-9_.]*):(.*)$").arg(indent));
    QHash<QString, QString> bindings;
    QString current;
    const QStringList lines = withoutComments(block).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (const auto match = bindingLine.match(line); match.hasMatch()) {
            current = match.captured(1);
            bindings.insert(current, match.captured(2));
        } else if (!current.isEmpty()) {
            bindings[current] += QLatin1Char('\n') + line;
        }
    }
    return bindings;
}

// `text` with all its whitespace removed, so that a binding compares the
// same however it is spaced or wrapped.
QString compact(QString text)
{
    static const QRegularExpression whitespace(QStringLiteral("\\s"));
    return text.remove(whitespace);
}

// DESIGN.md decision 78: the suffixes of the second line's keys, which
// ThemePolicy.migrateConfiguration folds into the secondary lyric keys and
// nothing reads after that. Their entries stay in main.xml for it.
QStringList legacySecondLineSuffixes()
{
    return {QStringLiteral("ShowTranslation"), QStringLiteral("SecondLineSource"),
            QStringLiteral("SecondLineColorEnabled"), QStringLiteral("SecondLineColor")};
}

// A gettext catalogue's translations, keyed as gettext keys them: the
// msgctxt, U+0004, then the msgid. Continuation lines are joined, escapes
// are left as written, and only the first plural form is kept.
QHash<QString, QString> catalogueEntries(const QString &po)
{
    QHash<QString, QString> entries;
    QString context;
    QString id;
    QString translation;
    QString *field = nullptr;
    const auto flush = [&] {
        if (!id.isEmpty()) {
            entries.insert(context + QChar(0x04) + id, translation);
        }
        context.clear();
        id.clear();
        translation.clear();
        field = nullptr;
    };
    const auto quoted = [](const QString &line) {
        const qsizetype first = line.indexOf(QLatin1Char('"'));
        const qsizetype last = line.lastIndexOf(QLatin1Char('"'));
        return first >= 0 && last > first ? line.mid(first + 1, last - first - 1) : QString();
    };
    const QStringList lines = po.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.trimmed().isEmpty()) {
            flush();
            continue;
        }
        if (line.startsWith(QLatin1String("msgctxt "))) {
            field = &context;
        } else if (line.startsWith(QLatin1String("msgid "))) {
            field = &id;
        } else if (line.startsWith(QLatin1String("msgstr ")) || line.startsWith(QLatin1String("msgstr[0] "))) {
            field = &translation;
        } else if (line.startsWith(QLatin1String("msg"))) {
            field = nullptr;
        } else if (!line.startsWith(QLatin1Char('"'))) {
            continue;
        }
        if (field) {
            field->append(quoted(line));
        }
    }
    flush();
    return entries;
}

QStringList filesUnder(const QString &dir, const QStringList &nameFilters)
{
    QStringList result;
    QDirIterator it(dir, nameFilters, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        result << it.next();
    }
    result.sort();
    return result;
}

} // namespace

class ConfigSchemaTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void schemaParsesToTheLastEntry()
    {
        const QByteArray xml = readAll(schemaPath());
        QVERIFY2(!xml.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(schemaPath())));

        bool hadError = false;
        QString errorText;
        qint64 errorLine = 0;
        const QStringList parsed = parsedEntryNames(xml, &hadError, &errorText, &errorLine);
        QVERIFY2(!hadError,
                 qPrintable(QStringLiteral("main.xml line %1: %2 -- KConfigLoader stops here and every later "
                                           "<entry> is silently dropped (%3 parsed so far, last one \"%4\")")
                                .arg(errorLine)
                                .arg(errorText)
                                .arg(parsed.size())
                                .arg(parsed.isEmpty() ? QString() : parsed.constLast())));

        // Textual count as the reference: independent of the XML parser, so a
        // parser that quietly stops early (rather than erroring) is caught too.
        const QRegularExpression entryTag(QStringLiteral("<entry\\s"));
        const int textual = static_cast<int>(QString::fromUtf8(xml).count(entryTag));
        QVERIFY(textual > 0);
        QCOMPARE(parsed.size(), textual);

        for (const QString &name : parsed) {
            QVERIFY2(!name.isEmpty(), "an <entry> without a name attribute");
        }
        QCOMPARE(QSet<QString>(parsed.cbegin(), parsed.cend()).size(), parsed.size());
    }

    // Every key the QML side asks for has to be declared, or it reads as
    // undefined at runtime with the same silence as a truncated schema.
    // Covers Plasmoid.configuration.<key> and root.appletConfig.<key> in QML,
    // configuration.<key> in ui/ JS files (TextPolicy.js takes the map as a
    // parameter), and cfg_<key> property declarations in the config pages.
    // A cfg_<key>Default declaration counts as declared when <key> is: the
    // configuration map lists every key's default under that name, and the
    // config dialog hands it to a page that declares it (DESIGN.md decision
    // 78's switches compare against it). Deliberately not the reverse
    // direction: a key can legitimately be read only through an indirect
    // path this scan cannot see.
    void everyReferencedKeyIsDeclared()
    {
        const QByteArray xml = readAll(schemaPath());
        bool hadError = false;
        QString errorText;
        qint64 errorLine = 0;
        const QStringList parsed = parsedEntryNames(xml, &hadError, &errorText, &errorLine);
        QVERIFY(!hadError);
        const QSet<QString> declared(parsed.cbegin(), parsed.cend());

        const QString uiDir = packageDir + QStringLiteral("/contents/ui");
        const QRegularExpression jsRead(QStringLiteral("\\bconfiguration\\.([A-Za-z_][A-Za-z0-9_]*)"));
        const QRegularExpression cfgDeclaration(
            QStringLiteral("\\bproperty\\s+(?:alias\\s+)?[A-Za-z_][A-Za-z0-9_.]*\\s+cfg_([A-Za-z_][A-Za-z0-9_]*)"));

        QStringList missing;
        int referencesSeen = 0;
        const QString defaultSuffix = QStringLiteral("Default");
        const auto scan = [&](const QString &path, const QRegularExpression &pattern, bool defaults) {
            const QString text = QString::fromUtf8(readAll(path));
            auto it = pattern.globalMatch(text);
            while (it.hasNext()) {
                const QString key = it.next().captured(1);
                ++referencesSeen;
                const bool companion = defaults && key.endsWith(defaultSuffix)
                    && declared.contains(key.chopped(defaultSuffix.size()));
                if (!declared.contains(key) && !companion) {
                    missing << QStringLiteral("%1: %2").arg(QDir(packageDir).relativeFilePath(path), key);
                }
            }
        };
        for (const QString &path : filesUnder(uiDir, {QStringLiteral("*.qml")})) {
            scan(path, qmlConfigRead, false);
            scan(path, cfgDeclaration, true);
        }
        for (const QString &path : filesUnder(uiDir, {QStringLiteral("*.js")})) {
            scan(path, jsRead, false);
        }

        QVERIFY2(referencesSeen > 0, "the scan found no configuration references at all -- pattern or path drift");
        missing.removeDuplicates();
        QVERIFY2(missing.isEmpty(),
                 qPrintable(QStringLiteral("referenced but not declared in main.xml:\n  %1")
                                .arg(missing.join(QStringLiteral("\n  ")))));
    }

    // DESIGN.md decision 76. The light set is read through keys built at run
    // time (AppearanceTheme.value(), the pages' sync), which the scan above
    // cannot see, so ThemePolicy.js's table stands in for them: every suffix
    // it lists needs its dark key, with the default the table gives for it,
    // and a light key of the same type; and no light key may exist without a
    // suffix in the table, except the ones decision 78 keeps for the
    // migration alone (legacySecondLineEntries below).
    void themeTableMatchesSchema()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        const QList<ThemedKey> table = themeTable();
        QVERIFY2(!table.isEmpty(), "ThemePolicy.js lost its darkDefaults markers");

        QHash<QString, QStringList> suffixes;
        QStringList problems;
        for (const ThemedKey &row : table) {
            const QString &form = row.form;
            const QString &suffix = row.suffix;
            const QString &value = row.defaultValue;
            suffixes[form] << suffix;

            const QString darkKey = form + suffix;
            const QString lightKey = form + QStringLiteral("Light") + suffix;
            if (!entries.contains(darkKey)) {
                problems << QStringLiteral("%1: not declared").arg(darkKey);
                continue;
            }
            if (entries.value(darkKey).defaultValue != value) {
                problems << QStringLiteral("%1: main.xml default \"%2\", ThemePolicy.js \"%3\"")
                                .arg(darkKey, entries.value(darkKey).defaultValue, value);
            }
            if (!entries.contains(lightKey)) {
                problems << QStringLiteral("%1: not declared").arg(lightKey);
            } else if (entries.value(lightKey).type != entries.value(darkKey).type) {
                problems << QStringLiteral("%1: type %2, %3 is %4")
                                .arg(lightKey, entries.value(lightKey).type, darkKey, entries.value(darkKey).type);
            }
        }
        QCOMPARE(suffixes.value(QStringLiteral("desktop")).size(), 37);
        QCOMPARE(suffixes.value(QStringLiteral("panel")).size(), 33);

        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            for (const QString &prefix : {QStringLiteral("desktopLight"), QStringLiteral("panelLight")}) {
                if (it.key().startsWith(prefix)) {
                    const QString formOf = prefix.chopped(5);
                    const QString suffix = it.key().mid(prefix.size());
                    if (!suffixes.value(formOf).contains(suffix) && !legacySecondLineSuffixes().contains(suffix)) {
                        problems << QStringLiteral("%1: no suffix in ThemePolicy.js").arg(it.key());
                    }
                }
            }
        }
        for (const QString &key : {QStringLiteral("desktopThemeMode"), QStringLiteral("panelThemeMode")}) {
            if (entries.value(key).defaultValue != QLatin1String("auto")) {
                problems << QStringLiteral("%1: missing or not defaulting to auto").arg(key);
            }
        }

        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 76's light defaults, derived from the dark ones so
    // that a light key whose default drifts is caught -- nothing else reads
    // them, and every other test passes with any value there. Non-colour
    // keys match their dark key, except that brightening is off (it fades
    // towards opaque white, which on dark text makes the sung word the
    // palest one) and so are the particles (decision 77: dark ink particles
    // are no light). The plate is #99ffffff and both strokes #ccffffff; every
    // other colour is the warm near-black #1f1b16 at the dark key's alpha,
    // opaque when the dark key has none.
    void lightDefaultsFollowTheDarkOnes()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        const QList<ThemedKey> table = themeTable();
        QVERIFY(!entries.isEmpty());
        QVERIFY(!table.isEmpty());

        const QHash<QString, QString> fixed = {
            {QStringLiteral("SolidColor"), QStringLiteral("#99ffffff")},
            {QStringLiteral("StrokeColor"), QStringLiteral("#ccffffff")},
            {QStringLiteral("TrackInfoStrokeColor"), QStringLiteral("#ccffffff")},
            {QStringLiteral("WordBrightness"), QStringLiteral("false")},
            {QStringLiteral("WordParticles"), QStringLiteral("false")},
        };
        const QRegularExpression colour(QStringLiteral("^#([0-9a-f]{2})?[0-9a-f]{6}$"));
        QStringList problems;
        for (const ThemedKey &row : table) {
            QString expected = fixed.value(row.suffix, row.defaultValue);
            if (!fixed.contains(row.suffix)) {
                if (const auto match = colour.match(row.defaultValue); match.hasMatch()) {
                    expected = QLatin1Char('#') + match.captured(1) + QStringLiteral("1f1b16");
                }
            }
            const QString lightKey = row.form + QStringLiteral("Light") + row.suffix;
            const QString actual = entries.value(lightKey).defaultValue;
            if (actual != expected) {
                problems << QStringLiteral("%1: default \"%2\", expected \"%3\"").arg(lightKey, actual, expected);
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 77's twelve keys, spelled out rather than derived:
    // the two tests above take what they expect from ThemePolicy.js's table
    // and the dark defaults, so a key dropped from both main.xml and the
    // table, or a default moved in both, passes them. The particles are on
    // in both dark sets and off in both light ones, the colour switch is off
    // everywhere, and the colour defaults to the default of the one it
    // replaces, the current word's, at full opacity.
    void wordParticleEntries()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        struct Expected {
            QString name;
            QString type;
            QString defaultValue;
        };
        QList<Expected> expected;
        for (const QString &form : {QStringLiteral("desktop"), QStringLiteral("panel")}) {
            for (const bool light : {false, true}) {
                const QString prefix = light ? form + QStringLiteral("Light") : form;
                expected.append({prefix + QStringLiteral("WordParticles"), QStringLiteral("Bool"),
                                 light ? QStringLiteral("false") : QStringLiteral("true")});
                expected.append({prefix + QStringLiteral("WordParticleColorEnabled"), QStringLiteral("Bool"),
                                 QStringLiteral("false")});
                expected.append({prefix + QStringLiteral("WordParticleColor"), QStringLiteral("String"),
                                 light ? QStringLiteral("#1f1b16") : QStringLiteral("#fffaf5")});
            }
        }
        QCOMPARE(expected.size(), 12);

        QStringList problems;
        for (const Expected &key : std::as_const(expected)) {
            if (!entries.contains(key.name)) {
                problems << QStringLiteral("%1: not declared").arg(key.name);
                continue;
            }
            const SchemaEntry entry = entries.value(key.name);
            if (entry.type != key.type || entry.defaultValue != key.defaultValue) {
                problems << QStringLiteral("%1: %2 \"%3\", expected %4 \"%5\"")
                                .arg(key.name, entry.type, entry.defaultValue, key.type, key.defaultValue);
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 78's keys in all four sets, spelled out for the
    // reason wordParticleEntries gives. The source defaults to the old pair's
    // default combination, translation on the desktop and none in a panel;
    // the colour keys keep the old ones' defaults; the font is off, and its
    // family, size and weight default to those of the main lyrics (34 px
    // bold on the desktop, 16 px regular in a panel), light sets alike.
    void secondaryLyricEntries()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        struct Expected {
            QString name;
            QString type;
            QString defaultValue;
        };
        QList<Expected> expected;
        for (const QString &form : {QStringLiteral("desktop"), QStringLiteral("panel")}) {
            const bool desktop = form == QLatin1String("desktop");
            for (const bool light : {false, true}) {
                const QString prefix = light ? form + QStringLiteral("Light") : form;
                expected.append({prefix + QStringLiteral("SecondaryLyricSource"), QStringLiteral("String"),
                                 desktop ? QStringLiteral("translation") : QStringLiteral("none")});
                expected.append({prefix + QStringLiteral("SecondaryLyricColorEnabled"), QStringLiteral("Bool"),
                                 QStringLiteral("false")});
                expected.append({prefix + QStringLiteral("SecondaryLyricColor"), QStringLiteral("String"),
                                 light ? QStringLiteral("#ad1f1b16") : QStringLiteral("#adfffaf5")});
                expected.append({prefix + QStringLiteral("SecondaryLyricFontEnabled"), QStringLiteral("Bool"),
                                 QStringLiteral("false")});
                expected.append({prefix + QStringLiteral("SecondaryLyricFontFamily"), QStringLiteral("String"),
                                 QString()});
                expected.append({prefix + QStringLiteral("SecondaryLyricFontSize"), QStringLiteral("Int"),
                                 desktop ? QStringLiteral("34") : QStringLiteral("16")});
                expected.append({prefix + QStringLiteral("SecondaryLyricFontWeight"), QStringLiteral("Int"),
                                 desktop ? QStringLiteral("700") : QStringLiteral("400")});
                expected.append({prefix + QStringLiteral("SecondaryLyricFontItalic"), QStringLiteral("Bool"),
                                 QStringLiteral("false")});
            }
        }
        QCOMPARE(expected.size(), 32);

        QStringList problems;
        for (const Expected &key : std::as_const(expected)) {
            if (!entries.contains(key.name)) {
                problems << QStringLiteral("%1: not declared").arg(key.name);
                continue;
            }
            const SchemaEntry entry = entries.value(key.name);
            if (entry.type != key.type || entry.defaultValue != key.defaultValue) {
                problems << QStringLiteral("%1: %2 \"%3\", expected %4 \"%5\"")
                                .arg(key.name, entry.type, entry.defaultValue, key.type, key.defaultValue);
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 80's four keys, spelled out for the reason
    // wordParticleEntries gives: the next line is on and blurred 25% in both
    // desktop sets. The panel has neither key in either set, and
    // compactRepresentation binds neither property, so a panel keeps
    // LyricsView's own showNextLine, false. mainReadsThemedKeysThroughItsTheme
    // covers fullRepresentation's two bindings.
    void nextLineEntries()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        struct Expected {
            QString name;
            QString type;
            QString defaultValue;
        };
        QList<Expected> expected;
        for (const QString &prefix : {QStringLiteral("desktop"), QStringLiteral("desktopLight")}) {
            expected.append({prefix + QStringLiteral("ShowNextLine"), QStringLiteral("Bool"), QStringLiteral("true")});
            expected.append({prefix + QStringLiteral("NextLineBlur"), QStringLiteral("Int"), QStringLiteral("25")});
        }
        QCOMPARE(expected.size(), 4);

        QStringList problems;
        for (const Expected &key : std::as_const(expected)) {
            if (!entries.contains(key.name)) {
                problems << QStringLiteral("%1: not declared").arg(key.name);
                continue;
            }
            const SchemaEntry entry = entries.value(key.name);
            if (entry.type != key.type || entry.defaultValue != key.defaultValue) {
                problems << QStringLiteral("%1: %2 \"%3\", expected %4 \"%5\"")
                                .arg(key.name, entry.type, entry.defaultValue, key.type, key.defaultValue);
            }
        }
        for (const QString &prefix : {QStringLiteral("panel"), QStringLiteral("panelLight")}) {
            for (const QString &suffix : {QStringLiteral("ShowNextLine"), QStringLiteral("NextLineBlur")}) {
                if (entries.contains(prefix + suffix)) {
                    problems << QStringLiteral("%1: declared, but a panel has no next line").arg(prefix + suffix);
                }
            }
        }

        const QString mainPath = packageDir + QStringLiteral("/contents/ui/main.qml");
        const QString main = QString::fromUtf8(readAll(mainPath));
        QVERIFY2(!main.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(mainPath)));
        const QString opening = QStringLiteral("compactRepresentation: LyricsView {");
        const qsizetype at = main.indexOf(opening);
        QVERIFY2(at >= 0, qPrintable(opening));
        const QHash<QString, QString> bindings = bindingsOf(braceBlock(main, at + opening.size() - 1));
        QVERIFY(bindings.contains(QStringLiteral("panelMode")));
        for (const QString &property : {QStringLiteral("showNextLine"), QStringLiteral("nextLineBlurPercent")}) {
            if (bindings.contains(property)) {
                problems << QStringLiteral("compactRepresentation binds %1").arg(property);
            }
        }

        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 81's key, spelled out for the reason
    // wordParticleEntries gives: an Int of 2000 ms, declared between 0 and
    // 5000. It is timing, not looks, so both sets share it -- no row in
    // ThemePolicy.js's table and no desktopLight copy -- and a panel has
    // none. main.qml gives it to its one LyricSource on the desktop alone,
    // clamped there, because the applet reads the key unclamped as it loads.
    // Measured with KConfig 6.30.0: a KConfigLoader built from a
    // KConfigGroup, as libplasma builds it, returns an out of range value as
    // stored until read() or load() is called. With libplasma 6.7.5 under
    // plasmoidviewer, gdb saw neither called after
    // Plasma::Applet::configScheme() built the loader; the disassembly of
    // Plasma::Applet::configChanged() shows it calls load(), so the value is
    // in range only once that has run. So the binding is pinned whole, clamp
    // included.
    void leadInEntry()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        const QString key = QStringLiteral("desktopLeadInMs");
        QVERIFY2(entries.contains(key), qPrintable(key));
        QCOMPARE(entries.value(key).type, QStringLiteral("Int"));
        const QHash<QString, QString> elements = entryElements(readAll(schemaPath()), key);
        QCOMPARE(elements, (QHash<QString, QString>{{QStringLiteral("default"), QStringLiteral("2000")},
                                                    {QStringLiteral("min"), QStringLiteral("0")},
                                                    {QStringLiteral("max"), QStringLiteral("5000")}}));
        for (const QString &other : {QStringLiteral("desktopLightLeadInMs"), QStringLiteral("panelLeadInMs"),
                                     QStringLiteral("panelLightLeadInMs")}) {
            QVERIFY2(!entries.contains(other), qPrintable(other));
        }
        const QList<ThemedKey> table = themeTable();
        QVERIFY2(!table.isEmpty(), "ThemePolicy.js lost its darkDefaults markers");
        for (const ThemedKey &row : table) {
            QVERIFY2(row.suffix != QLatin1String("LeadInMs"), qPrintable(row.form));
        }

        const QString mainPath = packageDir + QStringLiteral("/contents/ui/main.qml");
        const QString main = QString::fromUtf8(readAll(mainPath));
        QVERIFY2(!main.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(mainPath)));
        const QString opening = QStringLiteral("\n    LyricSource {");
        QCOMPARE(main.count(QStringLiteral("LyricSource {")), 1);
        const qsizetype at = main.indexOf(opening);
        QVERIFY2(at >= 0, qPrintable(opening));
        const QString block = braceBlock(main, at + opening.size() - 1);
        QVERIFY(!block.isEmpty());
        // Without its closing brace, which the last binding would take.
        const QHash<QString, QString> bindings = bindingsOf(block.chopped(1));
        QCOMPARE(compact(bindings.value(QStringLiteral("leadInMs"))),
                 QStringLiteral("root.onDesktop?Math.max(0,Math.min(5000,root.appletConfig.desktopLeadInMs)):0"));
    }

    // The sixteen entries decision 78 retires stay declared, with the types
    // and defaults they had: ThemePolicy.migrateConfiguration reads them
    // through key names built at run time, which neither
    // everyReferencedKeyIsDeclared nor the theme table sees, and an entry
    // gone from main.xml reads as undefined there -- every second line
    // would migrate to "none". Their defaults are also what an instance that
    // never changed them holds.
    void legacySecondLineEntries()
    {
        const QHash<QString, SchemaEntry> entries = parsedEntries(readAll(schemaPath()));
        QVERIFY(!entries.isEmpty());

        QStringList problems;
        int checked = 0;
        for (const QString &form : {QStringLiteral("desktop"), QStringLiteral("panel")}) {
            const bool desktop = form == QLatin1String("desktop");
            for (const bool light : {false, true}) {
                const QString prefix = light ? form + QStringLiteral("Light") : form;
                const QHash<QString, SchemaEntry> expected = {
                    {QStringLiteral("ShowTranslation"),
                     {QStringLiteral("Bool"), desktop ? QStringLiteral("true") : QStringLiteral("false")}},
                    {QStringLiteral("SecondLineSource"), {QStringLiteral("String"), QStringLiteral("translation")}},
                    {QStringLiteral("SecondLineColorEnabled"), {QStringLiteral("Bool"), QStringLiteral("false")}},
                    {QStringLiteral("SecondLineColor"),
                     {QStringLiteral("String"), light ? QStringLiteral("#ad1f1b16") : QStringLiteral("#adfffaf5")}},
                };
                for (const QString &suffix : legacySecondLineSuffixes()) {
                    const QString name = prefix + suffix;
                    const SchemaEntry want = expected.value(suffix);
                    ++checked;
                    if (!entries.contains(name)) {
                        problems << QStringLiteral("%1: not declared").arg(name);
                        continue;
                    }
                    const SchemaEntry entry = entries.value(name);
                    if (entry.type != want.type || entry.defaultValue != want.defaultValue) {
                        problems << QStringLiteral("%1: %2 \"%3\", expected %4 \"%5\"")
                                        .arg(name, entry.type, entry.defaultValue, want.type, want.defaultValue);
                    }
                }
            }
        }
        QCOMPARE(checked, 16);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));

        // And they are no themed key: the pages and main.qml never see them.
        for (const ThemedKey &row : themeTable()) {
            QVERIFY2(!legacySecondLineSuffixes().contains(row.suffix), qPrintable(row.suffix));
        }
    }

    // DESIGN.md decision 78 words the secondary lyrics source's "None"
    // 不显示, while the background and line transition rows' "None" stays
    // 无, so the secondary one is a message of its own, told apart by its
    // context. The QML suite runs untranslated, where every one of them
    // reads "None", so this checks the source and the zh_CN catalogue.
    void secondaryLyricNoneIsAMessageOfItsOwn()
    {
        const QString context = QStringLiteral("@item:inlistbox secondary lyrics source");
        const QString sectionPath = packageDir + QStringLiteral("/contents/ui/config/AppearanceSection.qml");
        const QString section = QString::fromUtf8(readAll(sectionPath));
        QVERIFY2(!section.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(sectionPath)));
        const qsizetype at = section.indexOf(QStringLiteral("objectName: \"secondaryLyricSourceComboBox\""));
        QVERIFY(at >= 0);
        const QString combo = withoutComments(braceBlock(section, section.lastIndexOf(QLatin1Char('{'), at)));
        QVERIFY(!combo.isEmpty());
        QVERIFY2(combo.contains(QStringLiteral("i18nc(\"%1\", \"None\")").arg(context)), qPrintable(combo));
        QVERIFY2(!combo.contains(QStringLiteral("i18n(\"None\")")), qPrintable(combo));

        const QString poPath = QDir::cleanPath(packageDir + QStringLiteral(
            "/../translations/zh_CN/plasma_applet_io.github.swim233.plasma-lyrics.po"));
        const QHash<QString, QString> zhCN = catalogueEntries(QString::fromUtf8(readAll(poPath)));
        QVERIFY2(!zhCN.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(poPath)));
        QCOMPARE(zhCN.value(context + QChar(0x04) + QStringLiteral("None")), QStringLiteral("不显示"));
        QCOMPARE(zhCN.value(QChar(0x04) + QStringLiteral("None")), QStringLiteral("无"));
        QCOMPARE(zhCN.value(QChar(0x04) + QStringLiteral("Secondary lyrics:")), QStringLiteral("副歌词："));
    }

    // DESIGN.md decision 76, main.qml's side. main.qml is a PlasmoidItem the
    // QML suite cannot instantiate, and qmllint cannot tell one key name from
    // another, so this reads its text. Each form factor has one
    // AppearanceTheme, id <form>Theme, over Plasmoid.configuration and fed
    // the root's plasmaStyleDark -- Kirigami.Theme reports the Plasma style
    // only on an Item of the widget, which a QtObject is not -- mounted only
    // while the root has a parent, and held still by the root's own
    // onParentChanged, the one place the style's colour arrives without the
    // style having changed; every
    // value() call on it passes a literal suffix from that form's table; each
    // representation reads every suffix of its own form and nothing from the
    // other form's theme; and no themed key, dark or light, is read straight
    // off Plasmoid.configuration, which would render that one set whatever
    // the Plasma style.
    void mainReadsThemedKeysThroughItsTheme()
    {
        const QList<ThemedKey> table = themeTable();
        QVERIFY(!table.isEmpty());
        QHash<QString, QStringList> suffixes;
        QSet<QString> themedKeys;
        for (const ThemedKey &row : table) {
            suffixes[row.form] << row.suffix;
            themedKeys << row.form + row.suffix << row.form + QStringLiteral("Light") + row.suffix;
        }

        const QString mainPath = packageDir + QStringLiteral("/contents/ui/main.qml");
        const QString main = QString::fromUtf8(readAll(mainPath));
        QVERIFY2(!main.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(mainPath)));
        QStringList problems;

        const QRegularExpression configBinding(
            QStringLiteral("\\breadonly\\s+property\\s+var\\s+appletConfig:\\s*Plasmoid\\.configuration\\s*\\n"));
        QVERIFY(configBinding.match(withoutComments(main)).hasMatch());
        QVERIFY2(qmlConfigRead.match(main).hasMatch(), "no configuration key reads found in main.qml");

        const QRegularExpression themeDeclaration(QStringLiteral("\\bAppearanceTheme\\s*\\{"));
        const QRegularExpression idLine(QStringLiteral("\\bid:\\s*(\\w+)"));
        const QRegularExpression formFactorLine(QStringLiteral("\\bformFactor:\\s*\"(\\w*)\""));
        const QRegularExpression configurationLine(QStringLiteral("\\bconfiguration:\\s*root\\.appletConfig\\s*\\n"));
        const QRegularExpression styleDarkLine(QStringLiteral("\\bstyleDark:\\s*root\\.plasmaStyleDark\\s*\\n"));
        const QRegularExpression mountedLine(QStringLiteral("\\bmounted:\\s*root\\.parent\\s*!==\\s*null\\s*\\n"));
        QStringList themeIds;
        for (auto it = themeDeclaration.globalMatch(main); it.hasNext();) {
            const QString block = braceBlock(main, it.next().capturedEnd() - 1);
            const QString id = idLine.match(block).captured(1);
            const QString form = formFactorLine.match(block).captured(1);
            if (id != form + QStringLiteral("Theme")) {
                problems << QStringLiteral("AppearanceTheme id \"%1\" with formFactor \"%2\"").arg(id, form);
            }
            if (!configurationLine.match(block).hasMatch()) {
                problems << QStringLiteral("%1: configuration is not root.appletConfig").arg(id);
            }
            if (!styleDarkLine.match(block).hasMatch()) {
                problems << QStringLiteral("%1: styleDark is not root.plasmaStyleDark").arg(id);
            }
            if (!mountedLine.match(block).hasMatch()) {
                problems << QStringLiteral("%1: mounted is not root.parent !== null").arg(id);
            }
            themeIds << id;
        }
        themeIds.sort();
        QCOMPARE(themeIds, QStringList({QStringLiteral("desktopTheme"), QStringLiteral("panelTheme")}));

        // Four spaces: the PlasmoidItem's own handler, not a nested item's.
        const QString parentHandler = QStringLiteral("\n    onParentChanged: {");
        const qsizetype handlerAt = main.indexOf(parentHandler);
        const QString handler = handlerAt < 0 ? QString() : braceBlock(main, handlerAt + parentHandler.size() - 1);
        for (const QString &id : {QStringLiteral("desktopTheme"), QStringLiteral("panelTheme")}) {
            if (!handler.contains(id + QStringLiteral(".holdStill();"))) {
                problems << QStringLiteral("the root's onParentChanged does not call %1.holdStill()").arg(id);
            }
        }

        // Every call, literal argument or not, so a suffix built at run time
        // is reported rather than skipped.
        const QRegularExpression valueCall(QStringLiteral("\\b(desktop|panel)Theme\\.value\\(([^)]*)\\)"));
        const QRegularExpression literalSuffix(QStringLiteral("^\"([A-Za-z]+)\"$"));
        for (auto it = valueCall.globalMatch(main); it.hasNext();) {
            const auto call = it.next();
            const auto suffix = literalSuffix.match(call.captured(2));
            if (!suffix.hasMatch()) {
                problems << QStringLiteral("%1: not a literal suffix").arg(call.captured(0));
            } else if (!suffixes.value(call.captured(1)).contains(suffix.captured(1))) {
                problems << QStringLiteral("%1: no such suffix in the %2 table").arg(call.captured(0), call.captured(1));
            }
        }

        // The LyricsView property each themed key binds, both forms alike;
        // the panel has neither the lift keys nor the next line's (DESIGN.md
        // decision 80) and so no rows for them.
        const QHash<QString, QString> themedProperty = {
            {QStringLiteral("PlateMode"), QStringLiteral("plateMode")},
            {QStringLiteral("SolidColor"), QStringLiteral("solidColor")},
            {QStringLiteral("TextColor"), QStringLiteral("textColor")},
            {QStringLiteral("Stroke"), QStringLiteral("strokeEnabled")},
            {QStringLiteral("StrokeColor"), QStringLiteral("strokeColor")},
            {QStringLiteral("FontFamily"), QStringLiteral("fontFamily")},
            {QStringLiteral("FontSize"), QStringLiteral("fontSize")},
            {QStringLiteral("FontWeight"), QStringLiteral("fontWeight")},
            {QStringLiteral("Overflow"), QStringLiteral("overflowMode")},
            {QStringLiteral("Animation"), QStringLiteral("animationMode")},
            {QStringLiteral("ShowNextLine"), QStringLiteral("showNextLine")},
            {QStringLiteral("NextLineBlur"), QStringLiteral("nextLineBlurPercent")},
            {QStringLiteral("SecondaryLyricSource"), QStringLiteral("secondaryLyricSource")},
            {QStringLiteral("SecondaryLyricColorEnabled"), QStringLiteral("secondaryLyricColorEnabled")},
            {QStringLiteral("SecondaryLyricColor"), QStringLiteral("secondaryLyricColor")},
            {QStringLiteral("SecondaryLyricFontEnabled"), QStringLiteral("secondaryLyricFontEnabled")},
            {QStringLiteral("SecondaryLyricFontFamily"), QStringLiteral("secondaryLyricFontFamily")},
            {QStringLiteral("SecondaryLyricFontSize"), QStringLiteral("secondaryLyricFontSize")},
            {QStringLiteral("SecondaryLyricFontWeight"), QStringLiteral("secondaryLyricFontWeight")},
            {QStringLiteral("SecondaryLyricFontItalic"), QStringLiteral("secondaryLyricFontItalic")},
            {QStringLiteral("LineHeight"), QStringLiteral("lineHeightPercent")},
            {QStringLiteral("WordByWord"), QStringLiteral("wordByWord")},
            {QStringLiteral("WordByWordSynthetic"), QStringLiteral("syntheticWordByWord")},
            {QStringLiteral("WordUnsungColor"), QStringLiteral("wordUnsungColor")},
            {QStringLiteral("WordActiveColor"), QStringLiteral("wordActiveColor")},
            {QStringLiteral("WordSungColor"), QStringLiteral("wordSungColor")},
            {QStringLiteral("WordLift"), QStringLiteral("wordLift")},
            {QStringLiteral("WordLiftPercent"), QStringLiteral("wordLiftPercent")},
            {QStringLiteral("WordBrightness"), QStringLiteral("wordBrightness")},
            {QStringLiteral("WordBrightnessPercent"), QStringLiteral("wordBrightnessPercent")},
            {QStringLiteral("WordBlurGlow"), QStringLiteral("wordBlurGlow")},
            {QStringLiteral("WordParticles"), QStringLiteral("wordParticles")},
            {QStringLiteral("WordParticleColorEnabled"), QStringLiteral("wordParticleColorEnabled")},
            {QStringLiteral("WordParticleColor"), QStringLiteral("wordParticleColor")},
            {QStringLiteral("TrackInfoColor"), QStringLiteral("trackInfoColor")},
            {QStringLiteral("TrackInfoStroke"), QStringLiteral("trackInfoStrokeEnabled")},
            {QStringLiteral("TrackInfoStrokeColor"), QStringLiteral("trackInfoStrokeColor")},
        };

        struct Representation {
            QString property;
            QString form;
            QString otherForm;
        };
        const Representation representations[] = {
            {QStringLiteral("compactRepresentation"), QStringLiteral("panel"), QStringLiteral("desktop")},
            {QStringLiteral("fullRepresentation"), QStringLiteral("desktop"), QStringLiteral("panel")},
        };
        for (const Representation &representation : representations) {
            const QString opening = representation.property + QStringLiteral(": LyricsView {");
            const qsizetype at = main.indexOf(opening);
            const QString block = at < 0 ? QString() : braceBlock(main, at + opening.size() - 1);
            if (block.isEmpty()) {
                problems << QStringLiteral("no complete \"%1\" block").arg(opening);
                continue;
            }
            // Comments left out, as in bindingsOf().
            QSet<QString> read;
            for (auto it = valueCall.globalMatch(withoutComments(block)); it.hasNext();) {
                const auto call = it.next();
                if (call.captured(1) == representation.form) {
                    read << literalSuffix.match(call.captured(2)).captured(1);
                }
            }
            for (const QString &suffix : suffixes.value(representation.form)) {
                if (!read.contains(suffix)) {
                    problems << QStringLiteral("%1 never reads %2Theme.value(\"%3\")")
                                    .arg(representation.property, representation.form, suffix);
                }
            }
            // Which property each key feeds. Reading every key somewhere is
            // not enough: two keys swapped between two properties are still
            // all read. So each key has to be read by the property this
            // table names for it, and each property that reads a key has to
            // read that key alone.
            const QHash<QString, QString> bindings = bindingsOf(block);
            for (auto it = bindings.cbegin(); it != bindings.cend(); ++it) {
                QStringList readHere;
                for (auto call = valueCall.globalMatch(it.value()); call.hasNext();) {
                    const auto match = call.next();
                    if (match.captured(1) == representation.form) {
                        readHere << literalSuffix.match(match.captured(2)).captured(1);
                    }
                }
                for (const QString &suffix : std::as_const(readHere)) {
                    const QString expected = themedProperty.value(suffix);
                    if (expected.isEmpty()) {
                        problems << QStringLiteral("%1: no property listed for %2 in this test").arg(representation.property, suffix);
                    } else if (expected != it.key()) {
                        problems << QStringLiteral("%1: %2 reads %3Theme.value(\"%4\"), which belongs to %5")
                                        .arg(representation.property, it.key(), representation.form, suffix, expected);
                    }
                }
                if (readHere.size() > 1) {
                    problems << QStringLiteral("%1: %2 reads %3 keys").arg(representation.property, it.key()).arg(readHere.size());
                }
            }
            for (const QString &suffix : suffixes.value(representation.form)) {
                const QString expected = themedProperty.value(suffix);
                if (expected.isEmpty()) {
                    problems << QStringLiteral("%1: no property listed for %2 in this test").arg(representation.property, suffix);
                } else if (!bindings.value(expected).contains(
                               QStringLiteral("%1Theme.value(\"%2\")").arg(representation.form, suffix))) {
                    problems << QStringLiteral("%1: %2 does not read %3Theme.value(\"%4\")")
                                    .arg(representation.property, expected, representation.form, suffix);
                }
            }
            // DESIGN.md decision 78. Reading the right key is not enough for
            // the secondary lyrics' family and weight: the family has to
            // resolve as the lyric family does, and the weight has to snap
            // onto the faces of that family -- not the lyric's -- in their
            // own slant. So the whole right-hand side of each is pinned,
            // whitespace aside, against the view's own id.
            const QString view = bindings.value(QStringLiteral("id")).trimmed();
            if (view.isEmpty()) {
                problems << QStringLiteral("%1 has no id").arg(representation.property);
            }
            const QList<std::pair<QString, QString>> pinned = {
                {QStringLiteral("secondaryLyricFontFamily"),
                 QStringLiteral("FontPolicy.lyricFamily(FontCatalog,%1Theme.value(\"SecondaryLyricFontFamily\"),"
                                "Kirigami.Theme.defaultFont.family)")
                     .arg(representation.form)},
                {QStringLiteral("secondaryLyricFontWeight"),
                 QStringLiteral("FontPolicy.renderWeight(FontCatalog,%1.secondaryLyricFontFamily,"
                                "%2Theme.value(\"SecondaryLyricFontWeight\"),%1.secondaryLyricFontItalic)")
                     .arg(view, representation.form)},
            };
            for (const auto &[property, expected] : pinned) {
                const QString actual = compact(bindings.value(property));
                if (actual != expected) {
                    problems << QStringLiteral("%1: %2 is \"%3\", expected \"%4\"")
                                    .arg(representation.property, property, actual, expected);
                }
            }
            if (block.contains(representation.otherForm + QStringLiteral("Theme."))) {
                problems << QStringLiteral("%1 reads %2Theme").arg(representation.property, representation.otherForm);
            }
            for (const QString &wiring : {QStringLiteral("animateColors: %1Theme.transitioning\n"),
                                          QStringLiteral("colorTransitionMs: %1Theme.transitionMs\n")}) {
                if (!block.contains(wiring.arg(representation.form))) {
                    problems << QStringLiteral("%1 lacks \"%2\"").arg(representation.property, wiring.arg(representation.form).trimmed());
                }
            }
        }

        for (auto it = qmlConfigRead.globalMatch(main); it.hasNext();) {
            const auto match = it.next();
            const QString key = match.captured(1);
            if (themedKeys.contains(key)) {
                problems << QStringLiteral("%1: read past the theme").arg(match.captured(0));
            }
        }

        problems.removeDuplicates();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }

    // DESIGN.md decision 79, the context menu's side, which main.qml holds
    // and so no QML test reaches. The three offset actions change this
    // song's own offset alone, with the same text in either mode: all three
    // are disabled without a current song and lyric reference
    // (canAdjustOffset), and the reset one also while this song's own
    // offset, trackOffsetMs, is 0, which its text shows. None reads the
    // effective offsetMs, which in global mode includes the global offset,
    // or globalOffsetEnabled. Any action that calls adjustOffset() or
    // resetOffset() counts as an offset action; each is told apart by its
    // handler, and its text and enabled are pinned whole, whitespace aside.
    void mainOffsetActionsReadTheTrackOffset()
    {
        const QString mainPath = packageDir + QStringLiteral("/contents/ui/main.qml");
        const QString main = QString::fromUtf8(readAll(mainPath));
        QVERIFY2(!main.isEmpty(), qPrintable(QStringLiteral("cannot read %1").arg(mainPath)));

        struct OffsetAction {
            QString onTriggered;
            QString text;
            QString enabled;
        };
        const QList<OffsetAction> expected = {
            {QStringLiteral("lyricSource.adjustOffset(-500)"), QStringLiteral("i18n(\"Lyrics 0.5 s earlier\")"),
             QStringLiteral("lyricSource.canAdjustOffset")},
            {QStringLiteral("lyricSource.adjustOffset(500)"), QStringLiteral("i18n(\"Lyrics 0.5 s later\")"),
             QStringLiteral("lyricSource.canAdjustOffset")},
            {QStringLiteral("lyricSource.resetOffset()"),
             QStringLiteral("i18n(\"Reset this song's offset (%1 ms)\", lyricSource.trackOffsetMs)"),
             QStringLiteral("lyricSource.canAdjustOffset && lyricSource.trackOffsetMs !== 0")},
        };

        const QRegularExpression actionDeclaration(QStringLiteral("\\bPlasmaCore\\.Action\\s*\\{"));
        const QRegularExpression offsetCall(QStringLiteral("\\blyricSource\\.(adjustOffset|resetOffset)\\s*\\("));
        const QRegularExpression forbiddenRead(QStringLiteral("\\blyricSource\\.(offsetMs|globalOffsetEnabled)\\b"));
        QStringList problems;
        QStringList found;
        for (auto it = actionDeclaration.globalMatch(main); it.hasNext();) {
            const QString block = braceBlock(main, it.next().capturedEnd() - 1);
            if (!offsetCall.match(withoutComments(block)).hasMatch()) {
                continue;
            }
            // Twelve spaces: an action in the root's contextualActions list.
            // The braces are left out, or the closing one would be read as
            // part of the last binding.
            const QHash<QString, QString> bindings = bindingsOf(block.mid(1, block.size() - 2), 12);
            const QString handler = compact(bindings.value(QStringLiteral("onTriggered")));
            const auto action = std::find_if(expected.cbegin(), expected.cend(), [&](const OffsetAction &candidate) {
                return compact(candidate.onTriggered) == handler;
            });
            if (action == expected.cend()) {
                problems << QStringLiteral("an offset action with onTriggered \"%1\", which this test does not list").arg(handler);
                continue;
            }
            found << handler;
            const std::pair<QString, QString> pinned[] = {
                {QStringLiteral("text"), action->text},
                {QStringLiteral("enabled"), action->enabled},
            };
            for (const auto &[property, expectedValue] : pinned) {
                const QString actual = compact(bindings.value(property));
                if (actual != compact(expectedValue)) {
                    problems << QStringLiteral("%1: %2 is \"%3\", expected \"%4\"")
                                    .arg(handler, property, actual, compact(expectedValue));
                }
            }
            for (auto read = forbiddenRead.globalMatch(withoutComments(block)); read.hasNext();) {
                problems << QStringLiteral("%1 reads %2").arg(handler, read.next().captured(0));
            }
        }
        for (const OffsetAction &action : expected) {
            const qsizetype count = found.count(compact(action.onTriggered));
            if (count != 1) {
                problems << QStringLiteral("%1 offset actions with onTriggered \"%2\", expected 1").arg(count).arg(action.onTriggered);
            }
        }

        problems.removeDuplicates();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("\n  ")).prepend(QStringLiteral("\n  "))));
    }
};

QTEST_GUILESS_MAIN(ConfigSchemaTest)

#include "tst_configschema.moc"
