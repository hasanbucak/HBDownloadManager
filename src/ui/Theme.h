#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

class QApplication;

// One visual system for the whole application: a single embedded typeface (IBM Plex Sans), four text
// sizes, one palette and one style sheet (resources/theme.qss). Widgets never set their own fonts or
// colors; they take an object name or a dynamic property that the style sheet knows.
namespace Theme {

// Text sizes in pixels (the only four used anywhere)
enum TextSize {
    SizeTitle = 18,
    SizeBody = 14,
    SizeSmall = 12,
    SizeLabel = 11
};

// Status tones shared by the table pills and progress bars
enum Tone {
    ToneActive = 0,
    ToneQueued,
    TonePaused,
    ToneError,
    ToneDone
};

enum IconKind {
    IconPlus = 0,
    IconPause,
    IconPlay,
    IconTrash,
    IconCheck,
    IconSettings,
    IconSearch
};

// Loads the fonts, the Fusion style, the palette and the style sheet. Call once, right after the
// QApplication is created and before any widget exists.
void apply(QApplication &app);

QString fontFamily();

QColor background();     // window ground
QColor surface();        // sidebar, toolbar, status bar
QColor raised();         // chips, buttons
QColor border();
QColor text();
QColor textSecondary();
QColor textMuted();
QColor accent();
QColor selection();
QColor track();          // empty part of a progress bar

QColor toneBar(Tone tone);
QColor tonePillBackground(Tone tone);
QColor tonePillText(Tone tone);

// Thin stroke icons drawn in code (no SVG plugin needed); `color` for the normal state, a dimmed
// copy is added for the disabled state
QIcon icon(IconKind kind, const QColor &color);

}
