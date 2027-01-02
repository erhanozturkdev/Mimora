#include "ui/global_shortcut.h"

#include <QCoreApplication>

#ifdef _WIN32
#include <windows.h>
#endif

namespace mimora {

#ifdef _WIN32

GlobalShortcut::GlobalShortcut(char key, bool withCtrlAlt) {
    static int lastId = 0;
    id_ = ++lastId % 0xBFFF;  // the range Windows leaves to applications
    const UINT modifiers = withCtrlAlt ? MOD_CONTROL | MOD_ALT : 0;
    active_ = RegisterHotKey(nullptr, id_, modifiers | MOD_NOREPEAT, static_cast<UINT>(key)) != 0;
    if (active_) QCoreApplication::instance()->installNativeEventFilter(this);
}

GlobalShortcut::~GlobalShortcut() {
    if (active_) UnregisterHotKey(nullptr, id_);
}

bool GlobalShortcut::nativeEventFilter(const QByteArray&, void* message, qintptr*) {
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_HOTKEY || msg->hwnd != nullptr ||
        msg->wParam != static_cast<WPARAM>(id_)) {
        return false;
    }
    // Later, because the receiver may delete this object.
    QMetaObject::invokeMethod(this, &GlobalShortcut::pressed, Qt::QueuedConnection);
    return true;
}

#else

GlobalShortcut::GlobalShortcut(char, bool) {}
GlobalShortcut::~GlobalShortcut() = default;
bool GlobalShortcut::nativeEventFilter(const QByteArray&, void*, qintptr*) { return false; }

#endif

}  // namespace mimora
