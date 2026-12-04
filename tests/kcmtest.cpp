/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

/*
    That the config module offers every knob the schema declares, and no others.

    The module binds its widgets to keys by object name -- a check box called
    `kcfg_snowOnPanels` is what makes that check box the snowOnPanels key -- and
    nothing anywhere checks the spelling. A key added to src/snowconfig.kcfg and
    forgotten here is a knob that simply is not in the dialog; a misspelt object
    name is a widget that moves and does nothing, which is worse, because it
    looks like it worked. Neither shows up as an error.

    The enum combo boxes carry the same risk twice over. KConfigDialogManager
    stores a non-editable combo box by its index, so a row added in the wrong
    place does not fail: it silently makes "Turning crystals" mean `depth`.

    So this loads the plugin that is actually built, walks its widgets, and holds
    them against the schema read as a file -- the same reading tests/settingstest
    does, and for the same reason: it is the file that is the source of truth,
    not what KConfigXT can be persuaded to say about itself.
*/

#include <KCModule>
#include <KPluginFactory>
#include <KPluginMetaData>

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLocale>
#include <QMetaProperty>
#include <QSlider>
#include <QStandardPaths>
#include <QTest>
#include <QWidget>
#include <QXmlStreamReader>

namespace
{

/** The keys of `[Effect-snow]`, in the order snowconfig.kcfg declares them. */
struct Schema {
    QStringList keys;
    /** The `<choice>` names of each enum key, in order. */
    QHash<QString, QStringList> choices;
    QHash<QString, QString> minimum;
    QHash<QString, QString> maximum;
};

Schema readSchema()
{
    Schema schema;

    QFile file(QStringLiteral(SNOW_KCFG_PATH));
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("could not open %s", SNOW_KCFG_PATH);
        return schema;
    }

    QXmlStreamReader xml(&file);
    QString key;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }

        const QStringView element = xml.name();
        if (element == QLatin1String("entry")) {
            key = xml.attributes().value(QLatin1String("name")).toString();
            schema.keys.append(key);
        } else if (element == QLatin1String("choice")) {
            schema.choices[key].append(xml.attributes().value(QLatin1String("name")).toString());
        } else if (element == QLatin1String("min")) {
            schema.minimum[key] = xml.readElementText();
        } else if (element == QLatin1String("max")) {
            schema.maximum[key] = xml.readElementText();
        }
    }

    return schema;
}

/** The key a `kcfg_`-named widget is bound to, or a null string if it is not. */
QString boundKey(const QWidget *widget)
{
    const QString name = widget->objectName();
    const QString prefix = QStringLiteral("kcfg_");
    return name.startsWith(prefix) ? name.mid(prefix.length()) : QString();
}

} // namespace

class KcmTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void offersEveryKeyAndNoOthers();
    void choicesAreTheSchemasInOrder();
    void choicesAreTheSchemasInOrder_data();
    void numericRangesComeFromTheSchema();
    void numericRangesComeFromTheSchema_data();
    void seasonDatesAreStoredWithoutAYear();
    void seasonDatesFollowTheSeasonalSwitch();
    void shedReachFollowsTheShakeOffSwitch();
    void shedReachShowsItsPercentage();
    void densityGoesBelowOne();

private:
    Schema m_schema;
    KCModule *m_module = nullptr;
};

void KcmTest::initTestCase()
{
    // The module opens kwinrc by name, which outside a compositor is the one in
    // the config home. Test mode moves that somewhere throwaway, so running the
    // tests reads the session's settings no more than it writes them -- and a
    // developer who has actually configured the effect does not get a different
    // answer from a developer who has not.
    QStandardPaths::setTestModeEnabled(true);

    m_schema = readSchema();
    QVERIFY(!m_schema.keys.isEmpty());

    // The plugin as built, rather than the class linked in: the object names and
    // the combo rows are only worth checking in the artefact that System
    // Settings will load.
    const KPluginMetaData metaData{QStringLiteral(SNOW_KCM_PATH)};
    QVERIFY2(metaData.isValid(), qPrintable(QStringLiteral(SNOW_KCM_PATH)));

    auto loaded = KPluginFactory::instantiatePlugin<KCModule>(metaData, nullptr, {});
    QVERIFY2(loaded, qPrintable(loaded.errorString));
    m_module = loaded.plugin;
}

void KcmTest::offersEveryKeyAndNoOthers()
{
    QStringList bound;
    const auto widgets = m_module->widget()->findChildren<QWidget *>();
    for (const QWidget *widget : widgets) {
        const QString key = boundKey(widget);
        if (!key.isEmpty()) {
            bound.append(key);
        }
    }

    // Sorted, because where a knob sits in the dialog is a matter of what goes
    // on which tab and in what order it reads; that it is there at all is not.
    bound.sort();
    QStringList expected = m_schema.keys;
    expected.sort();
    QCOMPARE(bound, expected);
}

void KcmTest::choicesAreTheSchemasInOrder_data()
{
    QTest::addColumn<QString>("key");
    QTest::newRow("flakeStyle") << QStringLiteral("flakeStyle");
    QTest::newRow("capStyle") << QStringLiteral("capStyle");
}

void KcmTest::choicesAreTheSchemasInOrder()
{
    QFETCH(QString, key);

    auto *combo = m_module->widget()->findChild<QComboBox *>(QStringLiteral("kcfg_") + key);
    QVERIFY(combo);
    // Binding by index only holds while the combo box cannot be typed into.
    QVERIFY(!combo->isEditable());

    QStringList rows;
    for (int row = 0; row < combo->count(); ++row) {
        rows.append(combo->itemData(row, Qt::UserRole).toString());
    }
    QCOMPARE(rows, m_schema.choices.value(key));
}

void KcmTest::numericRangesComeFromTheSchema_data()
{
    QTest::addColumn<QString>("key");
    for (const QString &key : std::as_const(m_schema.keys)) {
        if (m_schema.minimum.contains(key)) {
            QTest::newRow(qPrintable(key)) << key;
        }
    }
}

void KcmTest::numericRangesComeFromTheSchema()
{
    QFETCH(QString, key);

    QWidget *widget = m_module->widget()->findChild<QWidget *>(QStringLiteral("kcfg_") + key);
    QVERIFY(widget);

    // Whatever the widget is -- a slider, an int spin box, a double one -- the
    // bounds are properties, so this asks for them the same way for all three
    // and stays true if one of them is swapped for another. The one exception
    // is a slider whose positions are notches standing for real values: its
    // minimum and maximum are notch numbers, so its ends are asked for instead.
    const bool notched = widget->metaObject()->indexOfProperty("lightest") >= 0;
    QCOMPARE(QString::number(widget->property(notched ? "lightest" : "minimum").toDouble()),
             m_schema.minimum.value(key));
    QCOMPARE(QString::number(widget->property(notched ? "heaviest" : "maximum").toDouble()),
             m_schema.maximum.value(key));
}

void KcmTest::seasonDatesAreStoredWithoutAYear()
{
    // A plain date picker would be bound through its QDate and written to
    // kwinrc as a whole date, year and all; the schema says MM-DD. What
    // KConfigDialogManager reads and writes is the widget's USER property, so
    // that is what is checked -- against the schema's defaults, after a load
    // from an empty kwinrc.
    m_module->load();

    for (const auto &[key, expected] : {std::pair{QStringLiteral("seasonStart"), QStringLiteral("11-15")},
                                        std::pair{QStringLiteral("seasonEnd"), QStringLiteral("01-15")}}) {
        QWidget *widget = m_module->widget()->findChild<QWidget *>(QStringLiteral("kcfg_") + key);
        QVERIFY2(widget, qPrintable(key));

        const QMetaProperty user = widget->metaObject()->userProperty();
        QVERIFY(user.isValid());
        QCOMPARE(user.metaType(), QMetaType::fromType<QString>());
        QCOMPARE(user.read(widget).toString(), expected);

        // Feb 29 has to be pickable whatever year it is.
        QVERIFY(user.write(widget, QStringLiteral("02-29")));
        QCOMPARE(user.read(widget).toString(), QStringLiteral("02-29"));
        // Something that is not a day leaves it where it was.
        user.write(widget, QStringLiteral("02-30"));
        QCOMPARE(user.read(widget).toString(), QStringLiteral("02-29"));
    }

    m_module->load();
}

void KcmTest::seasonDatesFollowTheSeasonalSwitch()
{
    m_module->load();

    auto *seasonal = m_module->widget()->findChild<QCheckBox *>(QStringLiteral("kcfg_seasonal"));
    QWidget *start = m_module->widget()->findChild<QWidget *>(QStringLiteral("kcfg_seasonStart"));
    QWidget *end = m_module->widget()->findChild<QWidget *>(QStringLiteral("kcfg_seasonEnd"));
    QVERIFY(seasonal && start && end);

    // Off by default, and the dates greyed out with it.
    QVERIFY(!seasonal->isChecked());
    QVERIFY(!start->isEnabled());
    QVERIFY(!end->isEnabled());

    seasonal->setChecked(true);
    QVERIFY(start->isEnabled());
    QVERIFY(end->isEnabled());

    seasonal->setChecked(false);
    QVERIFY(!start->isEnabled());
    QVERIFY(!end->isEnabled());
}

void KcmTest::shedReachFollowsTheShakeOffSwitch()
{
    m_module->load();

    auto *shakeOff = m_module->widget()->findChild<QCheckBox *>(QStringLiteral("kcfg_shakeOffSnow"));
    QWidget *reach = m_module->widget()->findChild<QWidget *>(QStringLiteral("kcfg_shedReach"));
    QVERIFY(shakeOff && reach);

    // On by default, and the reach with it.
    QVERIFY(shakeOff->isChecked());
    QVERIFY(reach->isEnabled());

    shakeOff->setChecked(false);
    QVERIFY(!reach->isEnabled());

    shakeOff->setChecked(true);
    QVERIFY(reach->isEnabled());
}

void KcmTest::shedReachShowsItsPercentage()
{
    m_module->load();

    auto *reach = m_module->widget()->findChild<QSlider *>(QStringLiteral("kcfg_shedReach"));
    QVERIFY(reach);

    // The value, between the two captions -- and not KI18n's placeholder for a
    // message translated before it had its number.
    const auto shown = [reach] {
        const auto labels = reach->parentWidget()->findChildren<QLabel *>();
        for (const QLabel *label : labels) {
            if (label->text().endsWith(QLatin1Char('%'))) {
                return label->text();
            }
        }
        return QString();
    };
    QCOMPARE(shown(), QStringLiteral("%1%").arg(reach->value()));

    reach->setValue(70);
    QCOMPARE(shown(), QStringLiteral("70%"));
}

void KcmTest::densityGoesBelowOne()
{
    // The key is a real number, so what is bound has to be one: a slider bound
    // by its int value would write 0 for every notch under 1.
    m_module->load();

    auto *slider = m_module->widget()->findChild<QSlider *>(QStringLiteral("kcfg_density"));
    QVERIFY(slider);
    const QMetaProperty user = slider->metaObject()->userProperty();
    QVERIFY(user.isValid());
    QCOMPARE(user.metaType(), QMetaType::fromType<double>());

    // The default, after a load from an empty kwinrc.
    QCOMPARE(user.read(slider).toDouble(), 5.0);

    // All the way to the sparse end is the schema's minimum, not 1.
    slider->setValue(slider->minimum());
    QCOMPARE(user.read(slider).toDouble(), 0.1);
    slider->setValue(slider->maximum());
    QCOMPARE(user.read(slider).toDouble(), 10.0);

    // A density between notches -- a hand-edited kwinrc -- survives being shown.
    QVERIFY(user.write(slider, 0.3));
    QCOMPARE(user.read(slider).toDouble(), 0.3);

    // ...and the notch it rests on can still be picked, though picking it is
    // no move of the handle.
    const int resting = slider->value();
    QCOMPARE(resting, 1);
    slider->setSliderPosition(resting);
    slider->triggerAction(QAbstractSlider::SliderMove);
    QCOMPARE(user.read(slider).toDouble(), 0.25);

    // A screen reader is told the density, not the notch.
    QVERIFY(slider->accessibleDescription().contains(QLocale().toString(0.25)));

    m_module->load();
}

QTEST_MAIN(KcmTest)

#include "kcmtest.moc"
