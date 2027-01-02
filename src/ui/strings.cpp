#include "ui/strings.h"

namespace mimora {
namespace {

const char* words(Text id) {
    switch (id) {
        case Text::Nothing:
            return "";
        case Text::OnAir:
            return "On air";
        case Text::OnlyYou:
            return "Only you see this";
        case Text::GoLive:
            return "Go on air";
        case Text::StopLive:
            return "Stop";
        case Text::SeenAndHeard:
            return "Others see and hear you like this";
        case Text::OnlySeen:
            return "Others see you like this but do not hear you";
        case Text::OnlyHeard:
            return "Others hear you like this but do not see you";
        case Text::NotOnAir:
            return "Others do not see or hear you";
        case Text::ReadyHint:
            return "Go on air when you are ready";
        case Text::DelayHint:
            return "Your voice is about %1 ms late";
        case Text::ModelLoading:
            return "Getting the voice ready...";
        case Text::Listen:
            return "Hear myself";
        case Text::Record:
            return "Record";
        case Text::RecordAgain:
            return "Record again";
        case Text::FinishAndPlay:
            return "Finish and play";
        case Text::StopPlaying:
            return "Stop";
        case Text::ListenHint:
            return "Record, then hear yourself with this voice";
        case Text::SpeakHint:
            return "Speak, up to 2 minutes";
        case Text::PlayingHint:
            return "Only you hear this";
        case Text::ListenOnAir:
            return "Stop the broadcast first";
        case Text::SampleText:
            return "Sample text";
        case Text::SampleWords:
            return "Hello, can you hear me? It is sunny today and I went for a walk in the city. "
                   "An "
                   "old song was playing while I had my tea, and I sang along. How do I sound to "
                   "you?";
        case Text::Microphone:
            return "Microphone";
        case Text::Camera:
            return "Camera";
        case Text::CameraOff:
            return "The camera is off";
        case Text::ExamplePicture:
            return "The camera is off, this is an example";
        case Text::CameraStarting:
            return "Opening the camera...";
        case Text::NothingOn:
            return "Turn on the microphone or the camera first.";
        case Text::PersonaMe:
            return "Me";
        case Text::PersonaNight:
            return "Night";
        case Text::PersonaComic:
            return "Comic";
        case Text::PersonaBlocks:
            return "Blocks";
        case Text::NewPersona:
            return "New persona";
        case Text::PersonaNumber:
            return "Persona %1";
        case Text::PersonaName:
            return "Name of the persona";
        case Text::DeletePersona:
            return "Delete the persona";
        case Text::CopyPersona:
            return "Make a copy";
        case Text::PersonaOptions:
            return "Options of %1";
        case Text::PersonaDeleted:
            return "\"%1\" was deleted";
        case Text::Undo:
            return "Undo";
        case Text::DeleteQuestion:
            return "Delete \"%1\"?";
        case Text::Delete:
            return "Delete";
        case Text::Cancel:
            return "Cancel";
        case Text::MyVoice:
            return "My voice";
        case Text::VoiceOwn:
            return "My own voice";
        case Text::Pitch:
            return "Deeper or higher";
        case Text::Deep:
            return "Deeper";
        case Text::High:
            return "Higher";
        case Text::TuneVoice:
            return "Adjust this voice";
        case Text::TuneOwnVoice:
            return "Adjust my voice";
        case Text::TuneHint:
            return "In the middle the voice is as it was recorded. Far from it, it sounds "
                   "artificial.";
        case Text::OriginalVoice:
            return "Back to default";
        case Text::AddVoice:
            return "Add a voice";
        case Text::AddVoiceFile:
            return "From a file...";
        case Text::TrainFromRecordings:
            return "Train one from recordings...";
        case Text::MyPicture:
            return "My picture";
        case Text::FilterHint:
            return "You can choose several";
        case Text::DeepVoices:
            return "Deep";
        case Text::HighVoices:
            return "High";
        case Text::OtherVoices:
            return "Mine";
        case Text::NoOtherVoices:
            return "You have not added a voice yet.";
        case Text::TabFilter:
            return "Filter";
        case Text::TabMask:
            return "Mask";
        case Text::TabAvatar:
            return "Avatar";
        case Text::FilterNone:
            return "As it is";
        case Text::FilterGrayscale:
            return "Greyscale";
        case Text::FilterBlur:
            return "Blur";
        case Text::FilterPixelate:
            return "Blocks";
        case Text::FilterCartoon:
            return "Cartoon";
        case Text::FilterInvert:
            return "Negative";
        case Text::MaskNone:
            return "No mask";
        case Text::MaskFox:
            return "Fox";
        case Text::MaskCrystal:
            return "Crystal";
        case Text::AddMask:
            return "Add a mask";
        case Text::SaveTemplate:
            return "Save an empty template";
        case Text::TemplateFile:
            return "Mimora mask template";
        case Text::OwnMasks:
            return "My masks";
        case Text::MaskConsent:
            return "May you use this picture? If it shows the face of a real person, that person "
                   "must "
                   "have clearly agreed.";
        case Text::MaskFailed:
            return "This mask could not be used.";
        case Text::AvatarNone:
            return "No avatar";
        case Text::AddAvatar:
            return "Add an avatar";
        case Text::MeasureFace:
            return "Measure my face again";
        case Text::MeasureFaceHint:
            return "Look into the camera with a relaxed face for one second";
        case Text::OwnAvatars:
            return "My avatars";
        case Text::AvatarConsent:
            return "Are you allowed to use this character? If it looks like a real person, that "
                   "person must have agreed as well.";
        case Text::AvatarFailed:
            return "This avatar could not be used. Mimora needs a GLB or VRM file with ARKit "
                   "expressions.";
        case Text::ConsentQuestion:
            return "Is this your own voice, or do you have clear permission to use it?";
        case Text::ConsentYes:
            return "Yes, I may use it";
        case Text::Settings:
            return "Settings";
        case Text::Sound:
            return "Sound";
        case Text::Picture:
            return "Picture";
        case Text::General:
            return "General";
        case Text::Advanced:
            return "Advanced";
        case Text::AdvancedHint:
            return "You do not normally need to change anything here.";
        case Text::OutputHint:
            return "With VB-Cable, choose CABLE Output as the microphone in WhatsApp or Meet.";
        case Text::CameraHint:
            return "WhatsApp, Meet and others get your picture through it.";
        case Text::MirrorHint:
            return "Left and right change places, here and in the call.";
        case Text::SafetyHint:
            return "Raise it if the sound breaks up. Your voice then arrives a little later.";
        case Text::UiSounds:
            return "Sounds of the interface";
        case Text::UiSoundsHint:
            return "They stay silent while your microphone is in use.";
        case Text::Output:
            return "Your voice goes to";
        case Text::NotChosen:
            return "Not chosen";
        case Text::Encoder:
            return "Speech encoder";
        case Text::PitchModel:
            return "Pitch network";
        case Text::ReduceNoise:
            return "Reduce background noise";
        case Text::ReduceNoiseHint:
            return "For fans, keyboards and traffic. People talking in the background stay. Turn "
                   "it "
                   "off to sing or play an instrument.";
        case Text::UsePitchModel:
            return "Finer pitch for trained voices";
        case Text::PitchModelHint:
            return "The voice trembles and cracks less. Turn it off if people talking in the "
                   "background come through.";
        case Text::Browse:
            return "Choose";
        case Text::Voices:
            return "Voices you added";
        case Text::Remove:
            return "Remove";
        case Text::Safety:
            return "Safety buffer";
        case Text::Mirror:
            return "Mirror my picture";
        case Text::VirtualCamera:
            return "Virtual camera";
        case Text::Installed:
            return "Installed";
        case Text::InstallForWhatsApp:
            return "Add WhatsApp support";
        case Text::InstallCamera:
            return "Install";
        case Text::TestImage:
            return "Test image";
        case Text::Refresh:
            return "Look for devices again";
        case Text::Close:
            return "Close";
        case Text::Details:
            return "Measurements";
        case Text::Time:
            return "Running time";
        case Text::Latency:
            return "Latency (estimate)";
        case Text::Dropouts:
            return "Dropouts";
        case Text::LateCallbacks:
            return "Late callbacks";
        case Text::Device:
            return "Model runs on";
        case Text::FrameRate:
            return "Frame rate";
        case Text::Processing:
            return "Processing time";
        case Text::ShortcutHint:
            return "%1, then the number, changes the persona in any application";
        case Text::ShortcutTaken:
            return "Another application uses %1, so the shortcut does not work.";
        case Text::ChoosePersona:
            return "Change persona";
        case Text::OpenWindow:
            return "Open Mimora";
        case Text::Quit:
            return "Quit";
        case Text::GetCable:
            return "Get VB-Cable";
        case Text::NoCable:
            return "Your voice cannot be sent: VB-Cable is not installed.";
        case Text::ChooseOutput:
            return "Choose in the settings where your voice is sent.";
        case Text::NoSpeakers:
            return "No speakers or headphones were found.";
        case Text::Loop:
            return "VB-Cable cannot be both microphone and output.";
        case Text::DeviceLost:
            return "An audio device was disconnected or stopped.";
        case Text::MicDenied:
            return "Windows does not allow the microphone. See Settings > Privacy > Microphone.";
        case Text::AudioFailed:
            return "The sound could not be started.";
        case Text::EncoderNeeded:
            return "This voice also needs the speech encoder file.";
        case Text::PitchModelFailed:
            return "The pitch network could not be used, so the voice works without it.";
        case Text::ModelTooSlow:
            return "This computer is too slow for this voice, so it will break up. It needs a "
                   "graphics "
                   "card with DirectX 12.";
        case Text::ModelFailed:
            return "This voice could not be used.";
        case Text::CameraFailed:
            return "The camera sends no picture; another application may be using it. Choose the "
                   "camera named Mimora there, then turn the camera on here again.";
        case Text::CameraNotInstalled:
            return "Your picture cannot be sent: the virtual camera is not installed.";
        case Text::CameraInstalled:
            return "The virtual camera is installed. Restart applications that are already open.";
        case Text::CameraInstallFailed:
            return "The virtual camera could not be installed.";
        case Text::TrainVoice:
            return "Train a voice";
        case Text::TrainIntro:
            return "Mimora can learn a voice from recordings. They need clear speech of one "
                   "person, "
                   "without music: at least 3 minutes, better 10 to 20.";
        case Text::Recordings:
            return "Recordings";
        case Text::MoreFiles:
            return "%1 and %2 more";
        case Text::VoiceName:
            return "Name of the voice";
        case Text::TrainLength:
            return "Training time";
        case Text::Minutes:
            return "%1 minutes";
        case Text::MinutesUsual:
            return "%1 minutes (recommended)";
        case Text::TrainFolder:
            return "Training folder";
        case Text::TrainFolderNeeded:
            return "Choose the folder with the training tools.";
        case Text::TrainFolderGone:
            return "The training folder was not found. Choose it again.";
        case Text::TrainFolderIncomplete:
            return "Training is not possible yet. Missing:";
        case Text::PartPython:
            return "Python (folder venv)";
        case Text::PartBaseModels:
            return "Base voices (f0G48k.pth and f0D48k.pth in the folder models)";
        case Text::PartSpeechModel:
            return "Speech model (folder models/hubert_base)";
        case Text::PartNetworkCode:
            return "RVC code (folder code/rvc)";
        case Text::PartScripts:
            return "Mimora's own training files; install Mimora again";
        case Text::TrainSlow:
            return "Training uses the graphics card. Voices and masks may stutter meanwhile.";
        case Text::TrainMayClose:
            return "You may close this window, the training goes on.";
        case Text::StartTraining:
            return "Start training";
        case Text::TrainOnAir:
            return "You are on air. The training may make your voice and picture stutter. Start "
                   "anyway?";
        case Text::StartAnyway:
            return "Start anyway";
        case Text::StageCheck:
            return "Checking the recordings";
        case Text::StagePrepare:
            return "Preparing the recordings";
        case Text::StageTrain:
            return "Learning the voice";
        case Text::StageExport:
            return "Saving the voice";
        case Text::MinutesLeft:
            return "About %1 minutes left";
        case Text::MinuteLeft:
            return "About a minute left";
        case Text::SpeechFound:
            return "%1 minutes of speech found";
        case Text::WarnLittle:
            return "This is little speech, so the voice may turn out less alike. 10 minutes or "
                   "more "
                   "are better.";
        case Text::WarnNoisy:
            return "Loud background noise in %1 of %2 recordings.";
        case Text::WarnQuiet:
            return "Very quiet speech in %1 of %2 recordings.";
        case Text::WarnClipped:
            return "Recorded too loud and distorted: %1 of %2 recordings.";
        case Text::WarnNoSpeech:
            return "No speech in %1 of %2 recordings.";
        case Text::StopTraining:
            return "Stop training";
        case Text::StopTrainingQuestion:
            return "Stop the training? What was learned so far will be lost.";
        case Text::Stopping:
            return "Stopping...";
        case Text::QuitTrainingQuestion:
            return "A voice is being trained. If you quit now, what was learned so far will be "
                   "lost.";
        case Text::TrainDone:
            return "\"%1\" is ready";
        case Text::TrainDoneHint:
            return "It is in your list of voices.";
        case Text::UseVoice:
            return "Use this voice";
        case Text::TrainAnother:
            return "Train another voice";
        case Text::Back:
            return "Back";
        case Text::OpenLog:
            return "Open the log";
        case Text::TrainFailed:
            return "The voice could not be trained";
        case Text::TrainNotStarted:
            return "The training could not be started. Check the training folder and the free "
                   "space "
                   "on the disk.";
        case Text::TrainBusy:
            return "Another Mimora window is training a voice.";
        case Text::TrainNoGpu:
            return "Training needs an NVIDIA graphics card, and none was found.";
        case Text::TrainGpuMemory:
            return "The memory of the graphics card is full. Close games and other heavy "
                   "applications, then try again.";
        case Text::TrainUnreadable:
            return "This recording could not be read: %1";
        case Text::TrainTooShort:
            return "Only %1 minutes of speech were found. At least 3 minutes are needed.";
        case Text::TrainNoSpeech:
            return "No speech was found in the recordings.";
        case Text::TrainDiskFull:
            return "There is not enough space on the disk. 3 GB must be free.";
        case Text::TrainNotSaved:
            return "The voice was trained but could not be saved.";
        case Text::TrainCrashed:
            return "The training ended unexpectedly.";
        case Text::TrainingPercent:
            return "Training a voice: %1%";
        case Text::NewVoiceReady:
            return "The new voice is ready";
        case Text::Version:
            return "Version %1";
        case Text::About:
            return "About Mimora";
        case Text::Privacy:
            return "Privacy policy";
        case Text::PrivacyHint:
            return "Nothing is sent to the developer of Mimora.";
        case Text::Terms:
            return "Terms of use";
        case Text::Licences:
            return "Open-source licences";
        case Text::Open:
            return "Open";
        case Text::Welcome:
            return "Before you start";
        case Text::WelcomeText:
            return "Mimora changes your voice and picture with artificial intelligence. Use only "
                   "voices and faces that are yours or that you have clear permission for, never "
                   "pretend to be somebody else to deceive, and tell people that what they hear "
                   "and see is changed.<br><br>By choosing Agree you accept the <a "
                   "href=\"%1\">terms of use</a> and confirm that you have read the <a "
                   "href=\"%2\">privacy policy</a>.";
        case Text::Agree:
            return "Agree";
    }
    return "";
}

}  // namespace

QString text(Text id) { return QString::fromUtf8(words(id)); }

}  // namespace mimora
