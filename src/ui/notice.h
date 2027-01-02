#pragma once

#include <QString>

#include "ui/strings.h"

namespace mimora {

// Something the user should know, and the one thing they can do about it.
struct Notice {
    enum class Action { None, GetCable, InstallCamera, OpenSettings };

    Text id = Text::Nothing;
    Action action = Action::None;
    QString detail;  // from Windows or a library, in its own language; shown on hovering

    QString message() const { return text(id); }
};

}  // namespace mimora
