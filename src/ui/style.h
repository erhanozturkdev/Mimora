#pragma once

#include <QColor>
#include <QIcon>

class QApplication;

namespace mimora {

// Neutral greys, so that they do not tint the picture. Each colour has one meaning.
inline const QColor kGround(0x0b, 0x0b, 0x0c);
inline const QColor kSurface(0x17, 0x17, 0x19);
inline const QColor kRaised(0x29, 0x29, 0x2c);
inline const QColor kLine(0x4a, 0x49, 0x46);
inline const QColor kWell(0x07, 0x07, 0x08);  // also for text on one of the colours
inline const QColor kText(0xf7, 0xf3, 0xec);
inline const QColor kMuted(0xaa, 0xa7, 0xa1);
inline const QColor kChosen(0xfb, 0xee, 0xdd);     // what is chosen
inline const QColor kLive(0xff, 0x4b, 0x3a);       // others see or hear this
inline const QColor kHear(0x2b, 0xd5, 0x98);       // only the user hears this
inline const QColor kAttention(0xe8, 0xb1, 0x3a);  // something is missing

QIcon appIcon();

void applyStyle(QApplication& app);

}  // namespace mimora
