#pragma once

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QIcon>
#include <QImage>
#include <QPushButton>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <deque>
#include <vector>

namespace mimora {

// Windows lets people turn animations off.
bool canMove();

// A question that is only answered with yes by pressing that button.
bool ask(QWidget* parent, const QString& question, const QString& yes);

// The arrow is drawn here because a style sheet can only take it from an image file.
class ComboBox : public QComboBox {
    Q_OBJECT

public:
    ComboBox();

protected:
    void paintEvent(QPaintEvent* event) override;
};

// For the same reason the tick is drawn here.
class CheckBox : public QCheckBox {
    Q_OBJECT

public:
    using QCheckBox::QCheckBox;

protected:
    void paintEvent(QPaintEvent* event) override;
};

// Turns something on and off at once. Its words stand next to it.
class Switch : public QCheckBox {
    Q_OBJECT

public:
    explicit Switch(const QString& name);  // for screen readers

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& position) const override;
};

// One of a few choices, of which one is taken.
class ChoiceButton : public QAbstractButton {
    Q_OBJECT

public:
    explicit ChoiceButton(const QString& name);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;

private:
    bool byKey_ = false;  // only who uses the keyboard needs to see the focus
};

// A square button with a drawn symbol. The microphone and the camera are struck out while off.
class SymbolButton : public QPushButton {
    Q_OBJECT

public:
    enum class Symbol { Microphone, Camera, Settings, Play, Stop, Dot };

    explicit SymbolButton(Symbol symbol);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    const Symbol symbol_;
};

// One of the buttons that matter most. Its symbol stands in a block of its own.
class MainButton : public QPushButton {
    Q_OBJECT

public:
    void setSymbol(SymbolButton::Symbol symbol);
    void setShort(bool isShort);  // only the block, where there is no room for words
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    SymbolButton::Symbol symbol_ = SymbolButton::Symbol::Dot;
    bool short_ = false;
};

// A voice to choose: a line that swings slowly for a deep voice and fast for a high one.
class VoiceButton : public QAbstractButton {
    Q_OBJECT

public:
    VoiceButton(const QString& name, double swings);

    void setOwn() { own_ = true; }  // the voice of the user
    void setHearing(bool hearing);  // the user is listening to this voice
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void checkStateSet() override;
    void nextCheckState() override;

private:
    void animate();

    const double swings_;
    bool hearing_ = false;
    bool own_ = false;
    bool wasChecked_ = false;
    QVariantAnimation drawing_;  // of the line, after it was chosen
};

// Opens and closes a part of the window that is rarely needed. Its note tells what is in there.
class FoldButton : public QPushButton {
    Q_OBJECT

public:
    FoldButton();

    void setNote(const QString& note);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString note_;
};

// What the user has just recorded, and how far it has been played.
class Waveform : public QWidget {
    Q_OBJECT

public:
    Waveform();

    void clear();
    void record();  // from now on
    void addLevel(float peak);
    void play();
    bool isRecording() const { return state_ == State::Recording; }
    bool isPlaying() const { return state_ == State::Playing; }
    qint64 milliseconds() const;  // recorded or played so far

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    enum class State { Empty, Recording, Playing };

    State state_ = State::Empty;
    std::vector<float> levels_;
    qint64 length_ = 0;
    QElapsedTimer since_;
    QTimer timer_;
};

// A picture to choose, with its name below and an optional short note at the right.
class PictureButton : public QAbstractButton {
    Q_OBJECT

public:
    explicit PictureButton(int width);

    void setImage(const QImage& image);
    void setNote(const QString& note);
    void setLive(bool live);  // the frame of the chosen one turns red
    void addMenuButton(const QString& name);  // shown on the chosen one
    void setCompact(bool compact);            // only the name
    QSize sizeHint() const override;

signals:
    void menuRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void checkStateSet() override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    const int width_;
    QImage image_;
    QString note_;
    bool live_ = false;
    bool compact_ = false;
    QPushButton* menu_ = nullptr;
};

// What others get: the picture with the voice at its bottom in one frame, red while on air.
class Stage : public QWidget {
    Q_OBJECT

public:
    Stage();

    void setImage(const QImage& image);
    void addLevel(float peak);
    void setLive(bool live, const QString& badge);
    void setEmptyText(const QString& text);
    void setWords(const QString& words);  // to be read aloud; empty hides them
    void reveal();                        // opens like a curtain on a new look
    void setExample(const QImage& image);  // shown while there is no picture


protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QImage image_;
    std::deque<float> levels_;
    QString badge_;
    QString emptyText_;
    QString words_;
    QImage example_;
    QVariantAnimation curtain_;
    bool live_ = false;
};

}  // namespace mimora
