#include "ui/sounds.h"

#include <QByteArray>
#include <QSettings>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
// After windows.h
#include <mmsystem.h>
#endif

namespace mimora {
namespace {

constexpr int kRate = 44100;

struct Note {
    double hz;
    double start;
    double seconds;
    double volume;
};

// A whole WAV file, as Windows wants it.
QByteArray wave(const std::vector<Note>& notes) {
    double length = 0.0;
    for (const Note& note : notes) length = std::max(length, note.start + note.seconds);
    const int count = static_cast<int>((length + 0.02) * kRate);
    QByteArray file("RIFF....WAVEfmt ....................data....", 44);
    char* head = file.data();
    qToLittleEndian<quint32>(static_cast<quint32>(36 + 2 * count), head + 4);
    qToLittleEndian<quint32>(16, head + 16);
    qToLittleEndian<quint16>(1, head + 20);
    qToLittleEndian<quint16>(1, head + 22);
    qToLittleEndian<quint32>(kRate, head + 24);
    qToLittleEndian<quint32>(2 * kRate, head + 28);
    qToLittleEndian<quint16>(2, head + 32);
    qToLittleEndian<quint16>(16, head + 34);
    qToLittleEndian<quint32>(static_cast<quint32>(2 * count), head + 40);
    file.resize(44 + 2 * count);
    constexpr double kTwoPi = 6.283185307179586;
    for (int i = 0; i < count; ++i) {
        const double t = static_cast<double>(i) / kRate;
        double sum = 0.0;
        for (const Note& note : notes) {
            const double since = t - note.start;
            if (since < 0.0 || since > note.seconds) continue;
            // It starts softly and fades out, so that it does not click.
            const double rise = std::min(1.0, since / 0.006);
            const double fall = std::exp(-5.0 * since / note.seconds) * (1.0 - since / note.seconds);
            sum += note.volume * rise * fall * std::sin(kTwoPi * note.hz * since);
        }
        qToLittleEndian<qint16>(static_cast<qint16>(std::clamp(sum, -1.0, 1.0) * 32000.0),
                                file.data() + 44 + 2 * i);
    }
    return file;
}

}  // namespace

bool soundsOn() { return QSettings().value("uiSounds", true).toBool(); }

void setSoundsOn(bool on) { QSettings().setValue("uiSounds", on); }

void playSound(Sound sound) {
    if (!soundsOn()) return;
#ifdef Q_OS_WIN
    // They are played from this memory, so it has to stay.
    static const QByteArray tap = wave({{392.0, 0.0, 0.07, 0.10}});
    static const QByteArray on = wave({{392.0, 0.0, 0.20, 0.16}, {588.0, 0.11, 0.35, 0.16}});
    static const QByteArray off = wave({{588.0, 0.0, 0.20, 0.16}, {392.0, 0.11, 0.35, 0.16}});
    const QByteArray& file = sound == Sound::Tap ? tap : sound == Sound::LiveOn ? on : off;
    PlaySoundW(reinterpret_cast<LPCWSTR>(file.constData()), nullptr,
               SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
    Q_UNUSED(sound);
#endif
}

}  // namespace mimora
