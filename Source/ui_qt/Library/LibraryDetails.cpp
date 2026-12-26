#include "LibraryDetails.h"
#include <QDateTime>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRunnable>
#include <QScrollArea>
#include <QVBoxLayout>
#include "CoverCache.h"
#include "LibraryDelegate.h"
#include "LibraryFolders.h"
#include "LibraryModel.h"
#include "LibraryTheme.h"
#include "QStringUtils.h"
#include "SessionController.h"
#include "states/StateInfo.h"
#include "ui_shared/BootableUtils.h"
#include "ui_shared/BootablesProcesses.h"

enum
{
	PANEL_WIDTH = 300,
	CONTENT_WIDTH = PANEL_WIDTH - 44,
	COVER_WIDTH = 150,
};

static QLabel* AddText(QBoxLayout* layout, const char* name, bool muted)
{
	auto label = new QLabel();
	label->setObjectName(name);
	label->setTextFormat(Qt::PlainText);
	label->setWordWrap(true);
	label->setProperty("muted", muted);
	layout->addWidget(label);
	return label;
}

LibraryDetails::LibraryDetails(CoverCache* covers, QMenu* moreMenu, QWidget* parent)
    : QFrame(parent)
    , m_covers(covers)
{
	setObjectName("details");
	setFixedWidth(PANEL_WIDTH);
	m_threads.setMaxThreadCount(1);

	auto scrollArea = new QScrollArea(this);
	scrollArea->setObjectName("detailsScroll");
	scrollArea->setWidgetResizable(true);
	scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scrollArea->viewport()->setAutoFillBackground(false);
	scrollArea->setFocusPolicy(Qt::NoFocus);
	auto content = new QWidget();
	content->setObjectName("detailsContent");
	content->setAutoFillBackground(false);
	scrollArea->setWidget(content);
	auto outerLayout = new QVBoxLayout(this);
	outerLayout->setContentsMargins(0, 0, 0, 0);
	outerLayout->addWidget(scrollArea);

	auto layout = new QVBoxLayout(content);
	layout->setContentsMargins(20, 20, 20, 20);
	layout->setSpacing(10);

	m_cover = new QLabel();
	m_cover->setAlignment(Qt::AlignCenter);
	layout->addWidget(m_cover);

	m_title = AddText(layout, "title", false);
	auto titleFont = m_title->font();
	titleFont.setPointSizeF(titleFont.pointSizeF() * 1.35);
	titleFont.setBold(true);
	m_title->setFont(titleFont);
	m_facts = AddText(layout, "facts", true);
	m_warning = AddText(layout, "warning", false);
	m_warning->setProperty("warning", true);

	m_playButton = new QPushButton(tr("Play"));
	m_playButton->setObjectName("play");
	m_playButton->setProperty("primary", true);
	m_playButton->setMinimumHeight(40);
	layout->addWidget(m_playButton);

	auto buttons = new QHBoxLayout();
	auto settingsButton = new QPushButton(tr("Settings"));
	settingsButton->setObjectName("gameSettings");
	auto moreButton = new QPushButton(tr("More"));
	moreButton->setObjectName("more");
	moreButton->setMenu(moreMenu);
	buttons->addWidget(settingsButton);
	buttons->addWidget(moreButton);
	layout->addLayout(buttons);

	m_continueButton = new QPushButton();
	m_continueButton->setObjectName("continue");
	m_continueButton->setMinimumHeight(40);
	layout->addWidget(m_continueButton);
	m_statePicture = new QLabel();
	m_statePicture->setAlignment(Qt::AlignCenter);
	layout->addWidget(m_statePicture);

	m_overview = AddText(layout, "overview", false);
	m_path = AddText(layout, "path", true);
	m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addStretch();

	connect(m_playButton, &QPushButton::clicked, this, &LibraryDetails::PlayClicked);
	connect(m_continueButton, &QPushButton::clicked, this, &LibraryDetails::ContinueClicked);
	connect(settingsButton, &QPushButton::clicked, this, &LibraryDetails::SettingsClicked);
	connect(m_covers, &CoverCache::CoverLoaded, this, &LibraryDetails::UpdateCover);
}

LibraryDetails::~LibraryDetails()
{
	//What runs uses this object
	m_threads.clear();
	m_threads.waitForDone();
}

int LibraryDetails::GetLastStateSlot() const
{
	return m_lastStateSlot;
}

void LibraryDetails::ShowGame(const BootablesDb::Bootable& game, bool loaded)
{
	bool sameGame = (game.path == m_game.path) && (loaded == m_loaded);
	m_loaded = loaded;
	m_playButton->setText(loaded ? tr("Return to Game") : tr("Play"));
	m_game = game;
	m_title->setText(LibraryModel::MakeTitle(game));

	QStringList facts;
	facts.append(LibraryDelegate::GetTypeName(game.bootableType));
	if(!game.discId.empty()) facts.append(QString::fromStdString(game.discId));
	for(const auto& state : game.states)
	{
		//Such as "state-playable"
		auto name = QString::fromStdString(state.name);
		if(name.startsWith("state-")) facts.append(name.mid(6));
	}
	m_facts->setText(facts.join(QString::fromUtf8(" \u00b7 ")) + '\n' + LibraryModel::DescribeLastPlayed(game.lastBootedTime));

	m_overview->setText(QString::fromStdString(game.overview));
	m_overview->setVisible(!game.overview.empty());
	//Can be broken into lines at the separators
	auto path = PathToQString(game.path);
	path.replace('/', QString::fromUtf8("/\u200b"));
	path.replace('\\', QString::fromUtf8("\\\u200b"));
	m_path->setText(path);
	UpdateCover();

	//The answer for the same game rarely changes: don't make the panel jump
	if(!sameGame) ShowFileInfo(FILE_INFO());
	int request = ++m_request;
	m_threads.clear();
	m_threads.start(QRunnable::create([this, request, game]() {
		auto info = ReadFileInfo(game);
		QMetaObject::invokeMethod(
		    this, [this, request, info]() {
			    if(request == m_request) ShowFileInfo(info); },
		    Qt::QueuedConnection);
	}));
}

LibraryDetails::FILE_INFO LibraryDetails::ReadFileInfo(const BootablesDb::Bootable& game)
{
	FILE_INFO result;
	//Arcade machines have no file of their own to look for
	if(game.bootableType == BootableUtils::PS2_ARCADE) return result;
	std::string gameId;
	try
	{
		result.missing = !DoesBootableExist(game.path);
		//Reading a remote disc image only for this would take too long
		bool isRemote = LibraryFolders::IsRemote(game.path);
		if(result.missing || isRemote || !BootableUtils::TryGetGameId(game.path, &gameId)) return result;
	}
	catch(const std::exception&)
	{
		result.missing = true;
		return result;
	}

	fs::path path;
	for(int slot = 0; slot < SessionController::STATE_SLOT_COUNT; slot++)
	{
		auto slotPath = Play::CCore::GetStateSlotPath(gameId, slot);
		QFileInfo file(PathToQString(slotPath));
		if(!file.isFile()) continue;
		auto savedTime = file.lastModified().toMSecsSinceEpoch();
		if(savedTime <= result.savedTime) continue;
		result.savedTime = savedTime;
		result.slot = slot;
		path = slotPath;
	}
	if(result.slot < 0) return result;
	auto info = StateInfo::Read(path);
	if(!info.problem.empty())
	{
		//Can't be loaded
		result.slot = -1;
		return result;
	}
	result.picture.loadFromData(info.thumbnail.data(), static_cast<int>(info.thumbnail.size()), "BMP");
	return result;
}

void LibraryDetails::ShowFileInfo(const FILE_INFO& info)
{
	m_warning->setText(info.missing ? tr("The game's file can't be found. It may have been moved, or be on a drive that isn't connected.") : QString());
	m_warning->setVisible(info.missing);
	m_playButton->setEnabled(m_loaded || !info.missing);

	m_lastStateSlot = info.slot;
	bool hasState = (info.slot >= 0);
	m_continueButton->setVisible(hasState);
	if(hasState)
	{
		//"Continue" would sound like it returns to the game
		m_continueButton->setText((m_loaded ? tr("Load Slot %1") : tr("Continue from Slot %1")).arg(info.slot));
		m_continueButton->setToolTip(tr("Saved on %1").arg(QLocale().toString(QDateTime::fromMSecsSinceEpoch(info.savedTime), QLocale::ShortFormat)));
	}
	m_statePicture->setVisible(!info.picture.isNull());
	if(!info.picture.isNull())
	{
		qreal scale = devicePixelRatioF();
		auto picture = QPixmap::fromImage(info.picture.scaled(QSizeF(CONTENT_WIDTH * scale, CONTENT_WIDTH * scale).toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
		picture.setDevicePixelRatio(scale);
		m_statePicture->setPixmap(picture);
	}
}

void LibraryDetails::UpdateCover()
{
	if(m_game.path.empty()) return;
	qreal scale = devicePixelRatioF();
	QSizeF size(COVER_WIDTH, COVER_WIDTH * LibraryTheme::COVER_RATIO);
	QPixmap pixmap((size * scale).toSize());
	pixmap.setDevicePixelRatio(scale);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setFont(font());
	LibraryDelegate::DrawCover(painter, QRectF(QPointF(0.5, 0.5), size - QSizeF(1, 1)), m_covers->Find(m_game.discId), LibraryModel::MakeTitle(m_game), m_game.bootableType);
	painter.end();
	m_cover->setPixmap(pixmap);
}
