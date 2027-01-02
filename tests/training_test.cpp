#include <gtest/gtest.h>
#include <windows.h>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <functional>

#include "training/trainer_output.h"
#include "training/training_files.h"
#include "training/voice_trainer.h"

using namespace mimora;
using Kind = TrainerMessage::Kind;
using State = VoiceTrainer::State;

namespace {

bool waitFor(const std::function<bool()>& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > 20000) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

void touch(const QString& path, const QByteArray& content = "x") {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(content);
}

QByteArray contentOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool isRunning(DWORD id) {
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, id);
    if (!process) return false;
    const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
}

struct Training : testing::Test {
    QTemporaryDir folder;
    QString home = folder.path() + "/home";
    QString tools = folder.path() + "/tools";
    QString data = folder.path() + QString::fromUtf8("/data łéőżřů");
    TrainingJob job{home, {"a.wav"}, "Voice", 15, false};

    void SetUp() override {
        for (const char* name :
             {"models/f0G48k.pth", "models/f0D48k.pth", "models/hubert_base/config.json",
              "models/hubert_base/pytorch_model.bin", "code/rvc/infer/module/models.py",
              "code/rvc/configs/v2/48k.json"})
            touch(home + "/" + name);
        for (const char* name : {"training/train_voice.py", "export_onnx.py", "export_encoder.py"})
            touch(tools + "/" + name);
        QDir().mkpath(home + "/venv/Scripts");
        ASSERT_TRUE(QFile::copy(QCoreApplication::applicationDirPath() + "/fake_trainer.exe",
                                trainingPython(home)));
    }

    // Runs until it ends in some way.
    void run(VoiceTrainer& trainer, const char* mode) {
        qputenv("MIMORA_FAKE_TRAINER", mode);
        trainer.start(job);
        ASSERT_TRUE(waitFor([&] { return !trainer.isActive(); }));
        EXPECT_FALSE(QDir(data + "/training/work").exists());
    }

    // Starts the trainer that never ends and returns the process it has started itself.
    DWORD hang(VoiceTrainer& trainer) {
        qputenv("MIMORA_FAKE_TRAINER", "hang");
        trainer.start(job);
        EXPECT_TRUE(waitFor([&] { return !trainer.detail().isEmpty(); }));
        const DWORD child = trainer.detail().toULong();
        EXPECT_TRUE(isRunning(child));
        return child;
    }
};

}  // namespace

TEST(TrainerOutput, ReadsEveryKindOfLine) {
    TrainerMessage m = parseTrainerLine(R"({"event": "stage", "stage": "prepare"})");
    EXPECT_EQ(m.kind, Kind::Stage);
    EXPECT_EQ(m.stage, TrainingStage::Prepare);

    m = parseTrainerLine("{\"event\": \"progress\", \"progress\": 0.42, \"seconds_left\": 77}\r\n");
    EXPECT_EQ(m.kind, Kind::Progress);
    EXPECT_DOUBLE_EQ(m.progress, 0.42);
    EXPECT_EQ(m.secondsLeft, 77);

    m = parseTrainerLine(
        R"({"event": "recording", "file": "voice \u0142.wav", "speech_minutes": 3.5,)"
        R"( "contrast_db": 12.0, "warnings": ["noisy", "clipped", "something new"]})");
    EXPECT_EQ(m.kind, Kind::Recording);
    EXPECT_EQ(m.recording.file, QString::fromUtf8("voice ł.wav"));
    EXPECT_DOUBLE_EQ(m.recording.speechMinutes, 3.5);
    EXPECT_TRUE(m.recording.noisy && m.recording.clipped);
    EXPECT_FALSE(m.recording.quiet || m.recording.noSpeech);

    m = parseTrainerLine(R"({"event": "error", "code": "gpu_memory", "detail": ""})");
    EXPECT_EQ(m.kind, Kind::Error);
    EXPECT_EQ(m.error, TrainingError::GpuMemory);

    m = parseTrainerLine(R"({"event": "finished", "file": "C:\\v.onnx", "encoder": "C:\\e.onnx"})");
    EXPECT_EQ(m.kind, Kind::Finished);
    EXPECT_EQ(m.file, "C:\\v.onnx");
    EXPECT_EQ(m.encoder, "C:\\e.onnx");
}

TEST(TrainerOutput, IgnoresWhatItDoesNotKnow) {
    for (const char* line :
         {"", "\n", "Loading weights: 100%", "[1, 2]", "{\"event\": \"stage\"", "{}",
          R"({"event": "stage", "stage": "dance"})", R"({"event": "progress"})",
          R"({"event": "progress", "progress": "half"})", R"({"event": "finished"})",
          R"({"event": "later"})"})
        EXPECT_EQ(parseTrainerLine(line).kind, Kind::Unknown) << line;
}

TEST(TrainerOutput, KeepsValuesInRangeAndUnknownErrorsAsErrors) {
    const TrainerMessage high =
        parseTrainerLine(R"({"event": "progress", "progress": 7, "seconds_left": -5})");
    EXPECT_EQ(high.progress, 1.0);
    EXPECT_EQ(high.secondsLeft, 0);
    const TrainerMessage error =
        parseTrainerLine(R"({"event": "error", "code": "new", "detail": "x"})");
    EXPECT_EQ(error.error, TrainingError::Failed);
    EXPECT_EQ(error.detail, "x");
}

TEST_F(Training, NamesWhatIsMissing) {
    EXPECT_TRUE(missingParts(home, tools).empty());
    QFile::remove(home + "/models/f0D48k.pth");
    QFile::remove(home + "/code/rvc/configs/v2/48k.json");
    EXPECT_EQ(missingParts(home, tools),
              (std::vector{TrainingPart::BaseModels, TrainingPart::NetworkCode}));
    EXPECT_EQ(missingParts(folder.path() + "/nowhere", tools).size(), 4u);
    EXPECT_EQ(missingParts(home, home).back(), TrainingPart::Scripts);
}

TEST_F(Training, KeepsVoicesUnderAFreeAndValidName) {
    const QString voices = data + "/voices";
    const auto keep = [&](const QString& name) {
        touch(folder.path() + "/new.onnx", name.toUtf8());
        return keepVoice(folder.path() + "/new.onnx", name, voices);
    };
    EXPECT_EQ(keep("Ali"), voices + "/Ali.onnx");
    EXPECT_EQ(keep("Ali"), voices + "/Ali 2.onnx");
    EXPECT_EQ(contentOf(voices + "/Ali.onnx"), "Ali");
    EXPECT_EQ(keep(" ../a:b?. "), voices + "/..ab.onnx");
    EXPECT_EQ(keep("***"), voices + "/Mimora.onnx");
    EXPECT_TRUE(keepVoice(folder.path() + "/none.onnx", "None", voices).isEmpty());
}

TEST_F(Training, FinishedVoiceIsKept) {
    VoiceTrainer trainer(data, tools);
    job.withEncoder = true;
    QString voice, encoder;
    QObject::connect(&trainer, &VoiceTrainer::finished, [&](const QString& v, const QString& e) {
        voice = v;
        encoder = e;
    });
    run(trainer, "good");
    EXPECT_EQ(trainer.state(), State::Finished);
    EXPECT_EQ(trainer.voice(), data + "/voices/Voice.onnx");
    EXPECT_EQ(voice, trainer.voice());
    EXPECT_EQ(contentOf(voice), "voice");
    EXPECT_EQ(contentOf(encoder), "encoder");
    EXPECT_EQ(trainer.stage(), TrainingStage::Train);
    EXPECT_DOUBLE_EQ(trainer.progress(), 0.25);
    ASSERT_EQ(trainer.recordings().size(), 1u);
    EXPECT_TRUE(trainer.recordings()[0].noisy);

    // A second training starts from nothing.
    job.withEncoder = false;
    encoder = "old";
    run(trainer, "good");
    EXPECT_EQ(trainer.voice(), data + "/voices/Voice 2.onnx");
    EXPECT_TRUE(encoder.isEmpty());
    EXPECT_EQ(trainer.recordings().size(), 1u);
}

TEST_F(Training, ReasonOfTheTrainerIsPassedOn) {
    VoiceTrainer trainer(data, tools);
    run(trainer, "error");
    EXPECT_EQ(trainer.state(), State::Failed);
    EXPECT_EQ(trainer.error(), TrainingError::TooShort);
    EXPECT_EQ(trainer.detail(), "1.2");
    EXPECT_EQ(trainer.job().recordings, job.recordings);
    trainer.reset();
    EXPECT_EQ(trainer.state(), State::Idle);
}

TEST_F(Training, CrashIsReportedAndLeavesALog) {
    VoiceTrainer trainer(data, tools);
    run(trainer, "crash");
    EXPECT_EQ(trainer.state(), State::Failed);
    EXPECT_EQ(trainer.error(), TrainingError::Crashed);
    EXPECT_TRUE(contentOf(trainer.logFile()).contains("crashing"));
    run(trainer, "nothing");
    EXPECT_EQ(trainer.error(), TrainingError::Crashed);
    EXPECT_FALSE(QDir(data + "/voices").exists());
}

TEST_F(Training, MissingPythonIsReported) {
    VoiceTrainer trainer(data, tools);
    QFile::remove(trainingPython(home));
    run(trainer, "good");
    EXPECT_EQ(trainer.state(), State::Failed);
    EXPECT_EQ(trainer.error(), TrainingError::NotStarted);
}

TEST_F(Training, StopEndsEveryProcess) {
    VoiceTrainer trainer(data, tools);
    const DWORD child = hang(trainer);
    trainer.stop();
    EXPECT_EQ(trainer.state(), State::Stopping);
    ASSERT_TRUE(waitFor([&] { return !trainer.isActive(); }));
    EXPECT_EQ(trainer.state(), State::Idle);
    EXPECT_FALSE(isRunning(child));
    EXPECT_FALSE(QDir(data + "/training/work").exists());
    run(trainer, "good");
    EXPECT_EQ(trainer.state(), State::Finished);
}

TEST_F(Training, QuittingEndsEveryProcess) {
    DWORD child = 0;
    {
        VoiceTrainer trainer(data, tools);
        child = hang(trainer);
    }
    // Windows counts a process as ended a moment before its handle says so.
    EXPECT_TRUE(waitFor([&] { return !isRunning(child); }));
    EXPECT_FALSE(QDir(data + "/training/work").exists());
}

TEST_F(Training, RecordingsLeftByAForcedEndAreRemoved) {
    touch(data + "/training/work/parts/part_00000.flac");
    const VoiceTrainer trainer(data, tools);
    EXPECT_FALSE(QDir(data + "/training/work").exists());
}

TEST_F(Training, OnlyOneAtATime) {
    VoiceTrainer first(data, tools);
    hang(first);
    VoiceTrainer second(data, tools);
    second.start(job);
    EXPECT_EQ(second.state(), State::Failed);
    EXPECT_EQ(second.error(), TrainingError::Busy);
    EXPECT_EQ(first.state(), State::Running);
    EXPECT_TRUE(QDir(data + "/training/work").exists());
}

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
