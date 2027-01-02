#include "ui/style.h"

#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QImage>
#include <QPixmap>
#include <QStyleHints>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mimora {
namespace {

// Style sheets cannot use the colours of style.h, so the same values are repeated here.
constexpr const char* kStyleSheet = R"(
* { color: #f7f3ec; font-family: "Figtree", "Segoe UI Variable Text", "Segoe UI"; font-size: 15px; }
QWidget#window, QDialog, QMessageBox { background: #0b0b0c; }
QWidget#strip { background: #171719; }
QFrame#panel { background: #171719; border-top-left-radius: 1px; border-top-right-radius: 1px;
               border-bottom-right-radius: 1px; border-bottom-left-radius: 1px; }
QFrame#toast { background: #f7f3ec; border-radius: 1px; }
QFrame#toast QLabel { color: #070708; }
QFrame#toast QPushButton { background: transparent; color: #070708; font-weight: 700;
                           text-decoration: underline; padding: 0 8px; min-height: 30px; }
QScrollArea, QWidget#scrolled { background: transparent; border: none; }
QLabel#heading { font-family: "Gabarito", "Segoe UI Variable Display", "Segoe UI"; font-size: 19px;
                 font-weight: 600; }
QLabel#strong { font-weight: 600; }
QLabel#muted { color: #aaa7a1; font-size: 13px; }
QLabel#notice { color: #e8b13a; }
QLabel:disabled { color: #77757a; }

QAbstractButton#small { font-size: 13px; }

QPushButton { background: #29292c; border: 2px solid transparent; padding: 0 14px; min-height: 34px;
              border-top-left-radius: 1px; border-bottom-left-radius: 1px;
              border-top-right-radius: 1px; border-bottom-right-radius: 1px; }
QPushButton:hover { background: #3a3a3e; }
QPushButton:pressed { background: #171719; }
QPushButton:focus { border-color: #f7f3ec; }
QPushButton:disabled { color: #77757a; background: #1d1d1f; }
QPushButton::menu-indicator { image: none; width: 0; }
QPushButton#tab { background: transparent; color: #aaa7a1; border: none; border-radius: 0;
                  border-bottom: 3px solid #29292c; padding: 0 4px; min-height: 32px; }
QPushButton#tab:hover { color: #f7f3ec; }
QPushButton#tab:checked { color: #f7f3ec; font-weight: 600; border-bottom-color: #fbeedd; }
QPushButton#tab:focus { color: #ffffff; text-decoration: underline; }
QPushButton#quiet { background: transparent; color: #aaa7a1; text-align: left; padding: 0 6px; }
QPushButton#quiet:hover { color: #f7f3ec; background: #171719; }
QPushButton#fold { background: transparent; text-align: left; font-weight: 600; padding: 0 12px;
                   min-height: 38px; }
QPushButton#fold:hover { background: #29292c; }
QPushButton#fold:focus { border-color: #f7f3ec; }
QPushButton#tool { min-height: 38px; }
QPushButton#toggle { min-height: 42px; background: transparent; border-color: #7f7d79; }
QPushButton#toggle:checked { background: #29292c; border-color: transparent; }
QPushButton#toggle:hover { background: #3a3a3e; }
QPushButton#toggle:focus { border-color: #f7f3ec; }
QPushButton#more { min-height: 20px; max-height: 20px; padding: 0; font-weight: 700; }
QPushButton#new { background: transparent; border: 2px dashed #7f7d79; font-weight: 600; padding: 0;
                  border-top-left-radius: 1px; border-top-right-radius: 1px;
                  border-bottom-right-radius: 1px; border-bottom-left-radius: 1px; }
QPushButton#new:hover { background: #29292c; }
QPushButton#new:focus { border-color: #f7f3ec; }
QPushButton#air, QPushButton#record, QPushButton#play {
    font-family: "Gabarito", "Segoe UI Variable Display", "Segoe UI"; font-weight: 700;
    font-size: 16px; min-height: 44px; }
QPushButton#record, QPushButton#play { padding: 0 10px; }
QPushButton#record { border-top-left-radius: 1px; border-bottom-left-radius: 1px;
                     border-top-right-radius: 1px; border-bottom-right-radius: 1px; }
QPushButton#air, QPushButton#play {
    border-top-left-radius: 1px; border-bottom-left-radius: 1px; border-top-right-radius: 1px;
    border-bottom-right-radius: 1px; color: #070708; }
QPushButton#air { background: #f7f3ec; }
QPushButton#air:hover { background: #ffffff; }
QPushButton#air:focus { border-color: #6f747f; }
QPushButton#air[live="true"] { background: #ff4b3a; }
QPushButton#air[live="true"]:hover { background: #ff7769; }
QPushButton#air[live="true"]:focus { border-color: #ffffff; }
QPushButton#play { background: #2bd598; }
QPushButton#play:hover { background: #5be3b1; }
QPushButton#play:disabled { background: #1d1d1f; color: #77757a; }

QLineEdit#title { background: transparent; border: none; border-bottom: 2px solid transparent;
                  font-family: "Gabarito", "Segoe UI Variable Display", "Segoe UI"; font-size: 25px;
                  font-weight: 600; padding: 0; min-height: 36px; }
QLineEdit#title:hover { border-bottom-color: #4a4946; }
QLineEdit#title:focus { border-bottom-color: #f7f3ec; }
QLineEdit, QComboBox, QDoubleSpinBox {
    background: #171719; border: 1px solid #7f7d79; border-radius: 1px; padding: 0 10px;
    min-height: 34px; selection-background-color: #2a6b52;
}
QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus { border-color: #f7f3ec; }
QComboBox::drop-down { border: none; width: 30px; }
QComboBox::down-arrow { image: none; }
QComboBox QAbstractItemView { background: #171719; border: 1px solid #4a4946; outline: none;
                              selection-background-color: #3a3a3e; }

QCheckBox { spacing: 8px; min-height: 26px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid #aaa7a1; border-radius: 1px; }
QCheckBox::indicator:checked { background: #fbeedd; border: 1px solid #fbeedd; }
QCheckBox#hear::indicator:checked { background: #2bd598; border: 1px solid #2bd598; }
QCheckBox:focus { text-decoration: underline; }

QSlider { min-height: 26px; }
QSlider::groove:horizontal { height: 4px; background: #7f7d79; border-radius: 1px; }
QSlider::handle:horizontal { width: 14px; height: 22px; margin: -9px 0; border-radius: 1px;
                             background: #fbeedd; }
QSlider::handle:horizontal:focus { background: #fbeedd; border: 2px solid #ffffff; width: 10px;
                                   height: 18px; }

QProgressBar { background: #070708; border: none; border-radius: 1px; min-height: 8px;
               max-height: 8px; }
QProgressBar::chunk { background: #fbeedd; border-radius: 1px; }

QScrollBar:vertical { background: transparent; width: 8px; }
QScrollBar:horizontal { background: transparent; height: 8px; }
QScrollBar::handle { background: #4a4946; border-radius: 1px; }
QScrollBar::handle:vertical { min-height: 30px; }
QScrollBar::handle:horizontal { min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QMenu { background: #070708; border: 1px solid #4a4946; padding: 5px; }
QMenu::item { padding: 9px 22px; border-radius: 1px; }
QMenu::item:selected { background: #29292c; }
QToolTip { background: #070708; border: 1px solid #4a4946; }
)";

}  // namespace

QIcon appIcon() {
    QIcon icon;
#ifdef Q_OS_WIN
    // The one of the program file, see mimora.rc.
    for (const int size : {16, 20, 24, 32, 40, 48, 64, 128, 256}) {
        const auto picture = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0));
        if (!picture) continue;
        icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(picture)));
        DestroyIcon(picture);
    }
#endif
    return icon;
}

void applyStyle(QApplication& app) {
    app.setStyle("Fusion");
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    app.styleHints()->setColorScheme(Qt::ColorScheme::Dark);  // also darkens the title bar
#endif
    app.setWindowIcon(appIcon());
    // Mimora has its own letters; without the files those of Windows are used.
    const QDir fonts(QCoreApplication::applicationDirPath() + "/assets/fonts");
    for (const QString& file : fonts.entryList({"*.ttf"}, QDir::Files)) {
        QFontDatabase::addApplicationFont(fonts.filePath(file));
    }
    app.setStyleSheet(kStyleSheet);
}

}  // namespace mimora
