#include "DownloadDelegates.h"
#include "Theme.h"
#include <QApplication>
#include <QPainter>
#include <QPainterPath>

namespace {

QFont sizedFont(const QFont &base, int pixelSize, QFont::Weight weight) {
    QFont f(base);
    f.setPixelSize(pixelSize);
    f.setWeight(weight);
    return f;
}

void fillRounded(QPainter *p, const QRectF &r, qreal radius, const QColor &color) {
    QPainterPath path;
    path.addRoundedRect(r, radius, radius);
    p->fillPath(path, color);
}

// Lets the style draw the row ground (hover, selection, bottom rule) without any text
void drawCellGround(const QStyleOptionViewItem &opt, QPainter *p) {
    QStyleOptionViewItem ground(opt);
    ground.text.clear();
    ground.icon = QIcon();
    const QWidget *w = ground.widget;
    QStyle *style = w != NULL ? w->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &ground, p, w);
}

}

DownloadTableDelegate::DownloadTableDelegate(QObject *parent)
    : QStyledItemDelegate(parent), m_busyPhase(0.0) {
}

void DownloadTableDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                  const QModelIndex &index) const {
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    opt.state &= ~QStyle::State_HasFocus;
    const bool selected = (opt.state & QStyle::State_Selected) != 0;
    const QWidget *w = opt.widget;
    QStyle *style = w != NULL ? w->style() : QApplication::style();

    switch (index.column()) {
    case ColumnSize:
    case ColumnSpeed:
    case ColumnEta:
        opt.palette.setColor(QPalette::Text, Theme::textSecondary());
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
        return;
    case ColumnDate:
        opt.font = sizedFont(opt.font, Theme::SizeSmall, QFont::Normal);
        opt.palette.setColor(QPalette::Text, Theme::textMuted());
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
        return;
    case ColumnName:
    case ColumnProgress:
    case ColumnStatus:
        break;
    default:
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
        return;
    }

    const QString text = opt.text;
    drawCellGround(opt, painter);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect cell = opt.rect;
    const int midY = cell.center().y();

    if (index.column() == ColumnName) {
        const QRect inner = cell.adjusted(12, 0, -8, 0);
        const QRectF chip(inner.left(), midY - 15.5, 32, 32);
        fillRounded(painter, chip, 6, Theme::raised());
        painter->setFont(sizedFont(opt.font, Theme::SizeLabel, QFont::DemiBold));
        painter->setPen(QColor("#b4bac3"));
        painter->drawText(chip, Qt::AlignCenter, index.data(ExtRole).toString());

        const QRect nameRect(inner.left() + 44, cell.top(), inner.width() - 44, cell.height());
        painter->setFont(sizedFont(opt.font, Theme::SizeBody, QFont::Normal));
        painter->setPen(selected ? QColor(Qt::white) : Theme::text());
        const QString elided = painter->fontMetrics().elidedText(text, Qt::ElideMiddle, nameRect.width());
        painter->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
    } else if (index.column() == ColumnProgress) {
        const QRect inner = cell.adjusted(8, 0, -8, 0);
        const int pctWidth = 40;
        const QRectF bar(inner.left(), midY - 2.5, qMax(0, inner.width() - pctWidth - 8), 6);
        const Theme::Tone tone = static_cast<Theme::Tone>(index.data(ToneRole).toInt());
        fillRounded(painter, bar, 3, Theme::track());
        const qreal progress = index.data(ProgressRole).toDouble();
        if (progress < 0.0) {
            // Unknown size: a short segment sweeps across the track
            const qreal segment = bar.width() * 0.3;
            const qreal x = bar.left() - segment + (bar.width() + segment) * m_busyPhase;
            painter->setClipRect(bar);
            fillRounded(painter, QRectF(x, bar.top(), segment, bar.height()), 3, Theme::toneBar(tone));
            painter->setClipping(false);
        } else if (progress > 0.0) {
            fillRounded(painter, QRectF(bar.left(), bar.top(), qMax(6.0, bar.width() * qMin(progress, 1.0)), bar.height()),
                        3, Theme::toneBar(tone));
        }
        painter->setFont(sizedFont(opt.font, Theme::SizeSmall, QFont::Normal));
        painter->setPen(selected ? QColor(Qt::white) : QColor("#b4bac3"));
        painter->drawText(QRect(inner.right() - pctWidth, cell.top(), pctWidth, cell.height()),
                          Qt::AlignVCenter | Qt::AlignRight, text);
    } else {
        const QRect inner = cell.adjusted(8, 0, -8, 0);
        const Theme::Tone tone = static_cast<Theme::Tone>(index.data(ToneRole).toInt());
        painter->setFont(sizedFont(opt.font, Theme::SizeSmall, QFont::Medium));
        const QFontMetrics fm = painter->fontMetrics();
        const int padding = 10;
        const QString elided = fm.elidedText(text, Qt::ElideRight, qMax(0, inner.width() - 2 * padding));
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
        const int textWidth = fm.horizontalAdvance(elided);
#else
        const int textWidth = fm.width(elided);
#endif
        const QRectF pill(inner.left(), midY - 10.5, textWidth + 2 * padding, 22);
        fillRounded(painter, pill, 11, Theme::tonePillBackground(tone));
        painter->setPen(Theme::tonePillText(tone));
        painter->drawText(pill, Qt::AlignCenter, elided);
    }
    painter->restore();
}

CategoryDelegate::CategoryDelegate(QObject *parent)
    : QStyledItemDelegate(parent) {
}

QSize CategoryDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const {
    const QVariant fixed = index.data(Qt::SizeHintRole);
    if (fixed.isValid()) {
        return fixed.toSize();
    }
    return QSize(option.rect.width(), 36);
}

void CategoryDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                             const QModelIndex &index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect r = option.rect;
    const QString label = index.data(Qt::DisplayRole).toString();

    if (index.data(CategoryRole).toInt() < 0) {
        // Section heading, sitting on the bottom of its (taller) row
        QFont f = sizedFont(option.font, Theme::SizeLabel, QFont::Medium);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0.7);
        painter->setFont(f);
        painter->setPen(Theme::textMuted());
        painter->drawText(r.adjusted(12, 0, -12, -8), Qt::AlignLeft | Qt::AlignBottom, label);
        painter->restore();
        return;
    }

    const bool selected = (option.state & QStyle::State_Selected) != 0;
    const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
    const QRectF ground = QRectF(r).adjusted(0, 1, 0, -1);
    if (selected) {
        fillRounded(painter, ground, 6, QColor("#1f2a38"));
    } else if (hovered) {
        fillRounded(painter, ground, 6, QColor("#1a1e23"));
    }

    const QRect inner = r.adjusted(12, 0, -12, 0);
    painter->setFont(sizedFont(option.font, Theme::SizeSmall, QFont::Normal));
    painter->setPen(Theme::textMuted());
    const QString count = index.data(CountRole).toString();
    QRect countRect;
    painter->drawText(inner, Qt::AlignVCenter | Qt::AlignRight, count, &countRect);

    // The label takes what the count leaves and is elided, never cut, in a narrow sidebar
    painter->setFont(sizedFont(option.font, Theme::SizeBody, selected ? QFont::Medium : QFont::Normal));
    painter->setPen(selected ? QColor(Qt::white) : Theme::textSecondary());
    const QRect labelRect = inner.adjusted(0, 0, -(countRect.width() + 8), 0);
    painter->drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft,
                      painter->fontMetrics().elidedText(label, Qt::ElideRight, labelRect.width()));
    painter->restore();
}
