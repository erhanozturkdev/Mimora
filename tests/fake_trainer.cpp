// Stands in for Python in training_test.cpp. MIMORA_FAKE_TRAINER tells it how to behave.
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

void say(const std::string& line) {
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

std::string quoted(const std::filesystem::path& path) {
    return '"' + path.generic_u8string() + '"';
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    char value[32] = "";
    GetEnvironmentVariableA("MIMORA_FAKE_TRAINER", value, sizeof(value));
    const std::string mode = value;
    if (argc == 2 && std::wstring(argv[1]) == L"child") {
        Sleep(60000);
        return 0;
    }
    std::filesystem::path work;
    bool encoder = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring argument = argv[i];
        if (argument == L"--work" && i + 1 < argc) work = argv[i + 1];
        if (argument == L"--encoder") encoder = true;
    }

    say(R"({"event": "stage", "stage": "check"})");
    say(R"({"event": "recording", "file": "a.wav", "speech_minutes": 12.5, "warnings": ["noisy"]})");
    if (mode == "error") {
        say(R"({"event": "error", "code": "too_short", "detail": "1.2"})");
        return 1;
    }
    say("a line of some library");
    say(R"({"event": "stage", "stage": "train"})");
    say(R"({"event": "progress", "progress": 0.25, "seconds_left": 90})");
    if (mode == "crash") {
        std::fprintf(stderr, "crashing\n");
        std::fflush(stderr);
        TerminateProcess(GetCurrentProcess(), 0xC0000005);
    }
    if (mode == "hang") {
        // Like the python.exe of a virtual environment, which starts the real one.
        std::wstring command = L"\"" + std::wstring(argv[0]) + L"\" child";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                            &startup, &child))
            return 2;
        say(R"({"event": "error", "code": "failed", "detail": ")" +
            std::to_string(child.dwProcessId) + "\"}");
        Sleep(60000);
        return 0;
    }
    if (mode == "nothing") return 0;
    std::ofstream(work / "voice.onnx") << "voice";
    std::string line = R"({"event": "finished", "file": )" + quoted(work / "voice.onnx");
    if (encoder) {
        std::ofstream(work / "encoder.onnx") << "encoder";
        line += R"(, "encoder": )" + quoted(work / "encoder.onnx");
    }
    say(line + "}");
    return 0;
}
