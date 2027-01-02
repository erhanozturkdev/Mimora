#include "core/device_select.h"

#include <gtest/gtest.h>

using namespace mimora;

TEST(DeviceSelect, PicksVbCableForOutput) {
    const std::vector<AudioDevice> outputs = {
        {"Głośniki (Realtek(R) Audio)", "a", true},
        {"CABLE In 16ch (VB-Audio Virtual Cable)", "b", false},
        {"CABLE Input (VB-Audio Virtual Cable)", "c", false},
    };
    EXPECT_EQ(preferredOutput(outputs), 2);
}

TEST(DeviceSelect, FindsRenamedVbCable) {
    EXPECT_EQ(preferredOutput({{"Speakers", "a", true}, {"Sanal (VB-Audio Virtual Cable)", "b"}}),
              1);
}

TEST(DeviceSelect, PrefersTheUsualEndOfATranslatedVbCable) {
    const AudioDevice wide{"CABLE In 16 Ch (VB-Audio Virtual Cable)", "a", false};
    const AudioDevice usual{"Głośniki (VB-Audio Virtual Cable)", "b", false};
    EXPECT_EQ(preferredOutput({wide, usual}), 1);
    EXPECT_EQ(preferredOutput({usual, wide}), 0);
    EXPECT_EQ(preferredOutput({wide}), 0);
}

TEST(DeviceSelect, NeverFallsBackToSpeakers) {
    EXPECT_EQ(preferredOutput({{"Speakers", "a", true}}), -1);
}

TEST(DeviceSelect, SkipsVbCableAsMicrophone) {
    EXPECT_EQ(preferredInput({{"CABLE Output (VB-Audio Virtual Cable)", "a", true},
                              {"Mikrofon (USB)", "b", false}}),
              1);
    EXPECT_EQ(preferredInput({{"Line In", "a", false}, {"Mic", "b", true}}), 1);
    EXPECT_EQ(preferredInput({}), -1);
}
