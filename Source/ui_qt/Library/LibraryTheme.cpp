#include "LibraryTheme.h"

//Shared by both style sheets, so that menus look the same everywhere
static const char* const g_menuStyleSheet = R"(
QMenu { background: #1e2430; color: #eceff5; border: 1px solid #2b3342; padding: 4px; }
QMenu::item { padding: 6px 28px 6px 24px; border-radius: 6px; }
QMenu::item:selected { background: #2b3342; }
QMenu::item:disabled { color: #6b768a; }
QMenu::separator { height: 1px; background: #2b3342; margin: 4px 8px; }
QToolTip { background: #1e2430; color: #eceff5; border: 1px solid #2b3342; padding: 4px; }
)";

static const char* const g_libraryStyleSheet = R"(
LibraryView { background: #0c0e13; }
QLabel { color: #eceff5; background: transparent; }
QLabel[muted="true"] { color: #9ba6b9; }
QLabel[warning="true"] { color: #ffb0a8; }
#topBar, #details, #nowPlaying { background: #151922; }
#topBar { border-bottom: 1px solid #2b3342; }
#details { border-left: 1px solid #2b3342; }
#nowPlaying { border-bottom: 1px solid #2b3342; }
#detailsScroll, #detailsContent { background: transparent; border: none; }
#games { background: #0c0e13; border: none; outline: none; }
#games[dropping="true"], #empty[dropping="true"] { border: 2px dashed #8fb4ff; }

QLineEdit, QComboBox {
	background: #0c0e13; color: #eceff5; border: 1px solid #2b3342; border-radius: 8px;
	padding: 6px 10px; selection-background-color: #8fb4ff; selection-color: #0d1320;
}
QLineEdit:focus, QComboBox:focus { border-color: #8fb4ff; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/assets/chevron.png); width: 12px; height: 12px; }
QComboBox QAbstractItemView {
	background: #1e2430; color: #eceff5; border: 1px solid #2b3342; outline: none;
	selection-background-color: #2b3342; selection-color: #eceff5;
}

QPushButton {
	background: #1e2430; color: #eceff5; border: 1px solid #2b3342; border-radius: 8px; padding: 7px 14px;
}
QPushButton:hover, QPushButton:focus { border-color: #9ba6b9; }
QPushButton:pressed { background: #2b3342; }
QPushButton:disabled { color: #6b768a; border-color: #1e2430; }
QPushButton::menu-indicator { image: none; width: 0; }
QPushButton[primary="true"] { background: #8fb4ff; color: #0d1320; border-color: #8fb4ff; font-weight: 600; }
QPushButton[primary="true"]:hover, QPushButton[primary="true"]:focus { background: #b0caff; border-color: #eceff5; }
QPushButton[primary="true"]:disabled { background: #2b3342; color: #9ba6b9; border-color: #2b3342; }
QPushButton[tab="true"] { background: transparent; border: 1px solid transparent; color: #9ba6b9; padding: 6px 12px; }
QPushButton[tab="true"]:hover { color: #eceff5; }
QPushButton[tab="true"]:focus { border-color: #9ba6b9; }
QPushButton[tab="true"]:checked { background: #2b3342; color: #eceff5; }

QSlider::groove:horizontal { height: 4px; background: #2b3342; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8fb4ff; border-radius: 2px; }
QSlider::handle:horizontal { background: #eceff5; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:focus { background: #8fb4ff; }

QProgressBar { background: #151922; border: none; max-height: 3px; min-height: 3px; }
QProgressBar::chunk { background: #8fb4ff; }

QScrollBar:vertical { background: transparent; width: 12px; margin: 2px; }
QScrollBar::handle:vertical { background: #2b3342; border-radius: 4px; min-height: 36px; }
QScrollBar::handle:vertical:hover { background: #9ba6b9; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

static const char* const g_windowStyleSheet = R"(
QMenuBar { background: #0c0e13; color: #eceff5; border-bottom: 1px solid #2b3342; }
QMenuBar::item { background: transparent; padding: 5px 10px; }
QMenuBar::item:selected, QMenuBar::item:pressed { background: #2b3342; }
QStatusBar { background: #151922; color: #9ba6b9; border-top: 1px solid #2b3342; }
QStatusBar QLabel { color: #9ba6b9; padding: 0 4px; }
QStatusBar::item { border: none; }
)";

QString LibraryTheme::GetLibraryStyleSheet()
{
	return QString(g_libraryStyleSheet) + g_menuStyleSheet;
}

QString LibraryTheme::GetWindowStyleSheet()
{
	return QString(g_windowStyleSheet) + g_menuStyleSheet;
}
