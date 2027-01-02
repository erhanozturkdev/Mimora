#pragma once

namespace mimora {

enum class Sound { Tap, LiveOn, LiveOff };

// Short tones for the user. Never call it while the microphone is open: it would hear them from
// the speakers.
void playSound(Sound sound);

bool soundsOn();
void setSoundsOn(bool on);

}  // namespace mimora
