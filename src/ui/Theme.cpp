#include "Theme.h"
#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QStyleFactory>
#include <QToolTip>
#include <algorithm>

namespace {

QString s_family;

// The style sheet uses these names instead of raw colors, so the palette lives only here
struct Token {
    const char *name;
    const char *value;
};

const Token kTokens[] = {
    { "@background", "#121417" },
    { "@surface", "#16191d" },
    { "@sidebar", "#14171a" },
    { "@raised", "#1c2025" },
    { "@hover", "#23282e" },
    { "@pressed", "#171a1e" },
    { "@field", "#0f1114" },
    { "@border", "#2a2f36" },
    { "@divider", "#23272d" },
    { "@rowline", "#1f2328" },
    { "@text", "#e6e8eb" },
    { "@secondary", "#c9ced5" },
    { "@muted", "#8b929c" },
    { "@disabled", "#5d636b" },
    { "@accent", "#6ea8fe" },
    { "@accenthover", "#86b6ff" },
    { "@onaccent", "#0b1220" },
    { "@selection", "#1b2a3d" },
    { "@rowhover", "#171b20" },
    { "@warning", "#f3c76b" },
    { "@danger", "#ff9a9f" },
    { "@success", "#3ecf8e" },
    { "@failure", "#e5676e" }
};

QString token(const char *name) {
    for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); ++i) {
        if (qstrcmp(kTokens[i].name, name) == 0) {
            return QString::fromLatin1(kTokens[i].value);
        }
    }
    return QString();
}

QColor tokenColor(const char *name) {
    return QColor(token(name));
}

bool longerNameFirst(const Token &a, const Token &b) {
    return qstrlen(a.name) > qstrlen(b.name);
}

QString loadStyleSheet() {
    QFile f(QStringLiteral(":/theme/theme.qss"));
    if (!f.open(QIODevice::ReadOnly)) {
        return QString();
    }
    QString qss = QString::fromUtf8(f.readAll());
    // Longest name first: "@accenthover" must not be cut by "@accent"
    QList<Token> tokens;
    for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); ++i) {
        tokens.append(kTokens[i]);
    }
    std::sort(tokens.begin(), tokens.end(), longerNameFirst);
    for (int i = 0; i < tokens.size(); ++i) {
        qss.replace(QLatin1String(tokens.at(i).name), QLatin1String(tokens.at(i).value));
    }
    return qss;
}

QPalette darkPalette() {
    QPalette p;
    p.setColor(QPalette::Window, tokenColor("@background"));
    p.setColor(QPalette::WindowText, tokenColor("@text"));
    p.setColor(QPalette::Base, tokenColor("@field"));
    p.setColor(QPalette::AlternateBase, tokenColor("@surface"));
    p.setColor(QPalette::Text, tokenColor("@text"));
    p.setColor(QPalette::Button, tokenColor("@raised"));
    p.setColor(QPalette::ButtonText, tokenColor("@text"));
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, tokenColor("@accent"));
    p.setColor(QPalette::HighlightedText, tokenColor("@onaccent"));
    p.setColor(QPalette::ToolTipBase, tokenColor("@raised"));
    p.setColor(QPalette::ToolTipText, tokenColor("@text"));
    p.setColor(QPalette::Link, QColor("#8fb4ff"));
    p.setColor(QPalette::Light, tokenColor("@hover"));
    p.setColor(QPalette::Midlight, tokenColor("@border"));
    p.setColor(QPalette::Mid, tokenColor("@divider"));
    p.setColor(QPalette::Dark, tokenColor("@field"));
    p.setColor(QPalette::Shadow, Qt::black);
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    p.setColor(QPalette::PlaceholderText, QColor("#6b727c"));
#endif
    const QColor disabled = tokenColor("@disabled");
    p.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    p.setColor(QPalette::Disabled, QPalette::Text, disabled);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    return p;
}

void strokeIcon(QPainter &p, Theme::IconKind kind) {
    QPainterPath path;
    switch (kind) {
    case Theme::IconPlus:
        path.moveTo(12, 5); path.lineTo(12, 19);
        path.moveTo(5, 12); path.lineTo(19, 12);
        break;
    case Theme::IconPause:
        path.moveTo(9, 5); path.lineTo(9, 19);
        path.moveTo(15, 5); path.lineTo(15, 19);
        break;
    case Theme::IconPlay:
        path.moveTo(7, 5); path.lineTo(19, 12); path.lineTo(7, 19); path.closeSubpath();
        break;
    case Theme::IconTrash:
        path.moveTo(4, 7); path.lineTo(20, 7);
        path.moveTo(10, 11); path.lineTo(10, 17);
        path.moveTo(14, 11); path.lineTo(14, 17);
        path.moveTo(6, 7); path.lineTo(7, 20); path.lineTo(17, 20); path.lineTo(18, 7);
        path.moveTo(9, 7); path.lineTo(9, 4); path.lineTo(15, 4); path.lineTo(15, 7);
        break;
    case Theme::IconCheck:
        path.moveTo(5, 12); path.lineTo(10, 17); path.lineTo(19, 7);
        break;
    case Theme::IconSettings: {
        path.addEllipse(QPointF(12, 12), 3, 3);
        const qreal spokes[8][4] = {
            { 12, 2, 12, 5 }, { 12, 19, 12, 22 }, { 2, 12, 5, 12 }, { 19, 12, 22, 12 },
            { 4.9, 4.9, 7, 7 }, { 17, 17, 19.1, 19.1 }, { 4.9, 19.1, 7, 17 }, { 17, 7, 19.1, 4.9 }
        };
        for (int i = 0; i < 8; ++i) {
            path.moveTo(spokes[i][0], spokes[i][1]);
            path.lineTo(spokes[i][2], spokes[i][3]);
        }
        break;
    }
    case Theme::IconSearch:
        path.addEllipse(QPointF(11, 11), 6, 6);
        path.moveTo(20, 20); path.lineTo(15.5, 15.5);
        break;
    }
    p.drawPath(path);
}

QPixmap iconPixmap(Theme::IconKind kind, const QColor &color, int size, qreal dpr) {
    QPixmap pm(qRound(size * dpr), qRound(size * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);
    QPen pen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    strokeIcon(p, kind);
    return pm;
}

}

namespace Theme {

void apply(QApplication &app) {
    const char *files[] = { ":/fonts/IBMPlexSans-Regular.ttf", ":/fonts/IBMPlexSans-Medium.ttf",
                            ":/fonts/IBMPlexSans-SemiBold.ttf" };
    for (int i = 0; i < 3; ++i) {
        const int id = QFontDatabase::addApplicationFont(QString::fromLatin1(files[i]));
        if (id >= 0 && s_family.isEmpty()) {
            const QStringList families = QFontDatabase::applicationFontFamilies(id);
            if (!families.isEmpty()) {
                s_family = families.first();
            }
        }
    }

    // Fusion draws the same everywhere, so the style sheet and the palette are all that varies
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setPalette(darkPalette());

    QFont font = app.font();
    if (!s_family.isEmpty()) {
        font.setFamily(s_family);
    }
    font.setPixelSize(SizeBody);
    app.setFont(font);
    QToolTip::setFont(font);

    app.setStyleSheet(loadStyleSheet());
}

QString fontFamily() {
    return s_family.isEmpty() ? QApplication::font().family() : s_family;
}

QColor background() { return tokenColor("@background"); }
QColor surface() { return tokenColor("@surface"); }
QColor raised() { return QColor("#20252b"); }
QColor border() { return tokenColor("@border"); }
QColor text() { return tokenColor("@text"); }
QColor textSecondary() { return tokenColor("@secondary"); }
QColor textMuted() { return tokenColor("@muted"); }
QColor accent() { return tokenColor("@accent"); }
QColor selection() { return tokenColor("@selection"); }
QColor track() { return QColor("#262b31"); }

QColor toneBar(Tone tone) {
    switch (tone) {
    case ToneActive: return accent();
    case ToneQueued: return QColor("#3a4049");
    case TonePaused: return QColor("#d9a441");
    case ToneError: return tokenColor("@failure");
    case ToneDone: return tokenColor("@success");
    }
    return accent();
}

QColor tonePillBackground(Tone tone) {
    switch (tone) {
    case ToneActive: return QColor("#16304f");
    case ToneQueued: return QColor("#2a2f36");
    case TonePaused: return QColor("#3a2f14");
    case ToneError: return QColor("#431c1f");
    case ToneDone: return QColor("#123a2b");
    }
    return QColor("#2a2f36");
}

QColor tonePillText(Tone tone) {
    switch (tone) {
    case ToneActive: return QColor("#9cc4ff");
    case ToneQueued: return textSecondary();
    case TonePaused: return tokenColor("@warning");
    case ToneError: return tokenColor("@danger");
    case ToneDone: return QColor("#7fe0b0");
    }
    return textSecondary();
}

QIcon icon(IconKind kind, const QColor &color) {
    QColor dim = color;
    dim.setAlphaF(0.35);
    QIcon ic;
    const int sizes[] = { 16, 18 };
    const qreal ratios[] = { 1.0, 2.0 };
    for (int s = 0; s < 2; ++s) {
        for (int r = 0; r < 2; ++r) {
            ic.addPixmap(iconPixmap(kind, color, sizes[s], ratios[r]), QIcon::Normal);
            ic.addPixmap(iconPixmap(kind, dim, sizes[s], ratios[r]), QIcon::Disabled);
        }
    }
    return ic;
}

}
