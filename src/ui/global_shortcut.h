#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>

namespace mimora {

// A key that also works while another application is in front, and does not reach that
// application, for as long as this object exists.
class GlobalShortcut : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    // `key` is '0'..'9', 'A'..'Z' or kEscape. Ctrl+Alt with a digit must not be used: it is AltGr,
    // which types characters such as # and { on many keyboards.
    GlobalShortcut(char key, bool withCtrlAlt);
    ~GlobalShortcut() override;

    static constexpr char kEscape = 27;

    // False when another application already uses the key.
    bool isActive() const { return active_; }

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

signals:
    void pressed();

private:
    int id_ = 0;
    bool active_ = false;
};

}  // namespace mimora
