#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

/// The sign at the corner of a picture or text that says how many copies of it lie on one spot.
class CopyBadge : public QWidget
{
    Q_OBJECT

public:
    explicit CopyBadge(QWidget *parent);

    void showAt(const QRect &picture, int copies);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_copies { 0 };
};

/// The copies of a picture or text on one spot, the top one first, listed under it while Shift is held.
class CopyList : public QWidget
{
    Q_OBJECT

public:
    struct Row {
        QImage  thumb;
        QString name;
    };

    explicit CopyList(QWidget *parent);

    static QStringList namesOf(const QList<QByteArray> &blends);

    void showUnder(const QRect &picture, const QList<Row> &rows);
    void moveUnder(const QRect &picture);
    QRect reach() const;

Q_SIGNALS:
    void pulled(int row, const QPoint &globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRect rowRect(int row) const;
    int   rowAt(const QPoint &pos) const;

    QList<Row> m_rows;
    int        m_hot { -1 };
};
