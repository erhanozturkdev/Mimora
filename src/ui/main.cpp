#include <QApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>

#include "ui/main_window.h"
#include "ui/opening.h"
#include "ui/strings.h"
#include "ui/style.h"
#include "ui/user_files.h"

namespace {

// Raise it when the terms or the policy change in a way that people have to accept again.
constexpr int kTermsVersion = 1;

bool acceptTerms() {
    QSettings settings;
    if (settings.value("acceptedTerms").toInt() >= kTermsVersion) return true;
    using mimora::Text;
    QMessageBox box;
    box.setWindowTitle("Mimora");
    box.setTextFormat(Qt::RichText);
    box.setText("<b>" + mimora::text(Text::Welcome) + "</b>");
    box.setInformativeText(
        mimora::text(Text::WelcomeText)
            .arg(mimora::legalFile("terms.html").toString(QUrl::FullyEncoded),
                 mimora::legalFile("privacy.html").toString(QUrl::FullyEncoded)));
    const auto* agree = box.addButton(mimora::text(Text::Agree), QMessageBox::AcceptRole);
    box.addButton(mimora::text(Text::Quit), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() != agree) return false;
    settings.setValue("acceptedTerms", kTermsVersion);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("Mimora");
    app.setApplicationName("Mimora");
    app.setApplicationVersion(MIMORA_VERSION);
    mimora::applyStyle(app);
    try {
        // --null-audio replaces the real devices with simulated ones, to try the window anywhere.
        const bool simulated = app.arguments().contains("--null-audio");
        if (!simulated && !acceptTerms()) return 0;
        mimora::AudioEngine engine(simulated ? mimora::AudioEngine::Backend::Null
                                             : mimora::AudioEngine::Backend::System);
        mimora::MainWindow window(engine);
        mimora::Opening::play(&window);
        window.show();
        return app.exec();
    } catch (const mimora::AudioError& e) {
        QMessageBox::critical(nullptr, "Mimora", QString::fromUtf8(e.what()));
        return 1;
    }
}
