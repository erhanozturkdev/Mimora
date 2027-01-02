#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

namespace mimora {

// Lies over the window when Mimora starts: the hood of the icon comes down, its eyes open, and
// then its empty face becomes the window. A click or a key ends it. It deletes itself.
class Opening : public QWidget {
    Q_OBJECT

public:
    static constexpr int kLength = 2000;  // milliseconds

    // Does nothing where Windows is told not to animate.
    static void play(QWidget* window);

    explicit Opening(QWidget* window);
    void setTime(double milliseconds);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void step();
    void finish();

    QTimer timer_;
    QElapsedTimer clock_;
    double time_ = 0.0;
};

}  // namespace mimora
