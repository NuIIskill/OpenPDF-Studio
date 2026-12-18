#pragma once

#include <QObject>

/// Which arrangement the user wants, and how large a point is on the screen for it.
class Look : public QObject
{
    Q_OBJECT
public:
    enum Choice { Automatic, Phone, Desktop };

    static Look *instance();

    Choice choice() const { return m_choice; }
    void choose(Choice choice);

    /// Bars above and below the page instead of beside it.
    bool stacked(const QSize &window) const;
    double scale() const;

Q_SIGNALS:
    void changed();

private:
    Look();
    Choice m_choice { Automatic };
};
