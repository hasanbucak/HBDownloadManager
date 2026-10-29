#pragma once

#include <QStyledItemDelegate>

// Draws the main download table: a file-type chip beside the name, a thin progress bar with the
// percentage, and the status as a colored pill. The plain text columns go through the style.
class DownloadTableDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    enum Column {
        ColumnName = 0,
        ColumnSize,
        ColumnProgress,
        ColumnSpeed,
        ColumnEta,
        ColumnStatus,
        ColumnDate
    };
    enum Role {
        IdRole = Qt::UserRole,        // column 0: download id
        ExtRole = Qt::UserRole + 1,   // column 0: chip text ("MP4")
        ProgressRole,                 // column 2: 0..1, or -1 for a running download of unknown size
        ToneRole                      // columns 2 and 5: Theme::Tone
    };

    explicit DownloadTableDelegate(QObject *parent = NULL);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    // Position of the moving segment on busy bars, 0..1 (advanced by the owner's timer)
    void setBusyPhase(qreal phase) { m_busyPhase = phase; }

private:
    qreal m_busyPhase;
};

// Draws the category sidebar: small caps section headings, rows with the count on the right
class CategoryDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    enum Role {
        CategoryRole = Qt::UserRole,  // category id, -1 for a section heading
        CountRole = Qt::UserRole + 1
    };

    explicit CategoryDelegate(QObject *parent = NULL);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};
