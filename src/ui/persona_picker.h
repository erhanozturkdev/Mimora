#pragma once

#include <QPushButton>
#include <QTimer>
#include <QWidget>
#include <memory>
#include <vector>

#include "ui/global_shortcut.h"
#include "ui/persona.h"
#include "ui/widgets.h"

class QGridLayout;

namespace mimora {

// Appears over other applications to change the persona with one digit or click, and goes away.
// It never takes the keyboard from the application in front; only the digits and Esc come here
// while it is open.
class PersonaPicker : public QWidget {
    Q_OBJECT

public:
    PersonaPicker();

    void toggle();
    void setPersonas(const std::vector<Persona>& personas);
    void setSamples(const std::vector<QImage>& samples);  // one for each persona
    void setState(int current, bool live, bool microphone, bool camera);

signals:
    void chosen(int index);
    void liveClicked();
    void microphoneClicked();
    void cameraClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void choose(int index);
    void showSamples();

    QGridLayout* grid_;
    SymbolButton* microphoneButton_;
    SymbolButton* cameraButton_;
    MainButton* liveButton_;
    std::vector<Persona> personas_;
    std::vector<QImage> samples_;
    std::vector<PictureButton*> buttons_;
    std::vector<std::unique_ptr<GlobalShortcut>> keys_;
    bool live_ = false;
    QTimer closeTimer_;
};

}  // namespace mimora
