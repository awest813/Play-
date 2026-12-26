#include "LibraryView.h"
#include <algorithm>
#include <future>
#include <map>
#include <system_error>
#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include "AppConfig.h"
#include "ContinuationChecker.h"
#include "CoverCache.h"
#include "LibraryDelegate.h"
#include "LibraryDetails.h"
#include "LibraryFolders.h"
#include "LibraryGamepad.h"
#include "LibraryModel.h"
#include "LibraryTheme.h"
#include "QStringUtils.h"
#include "QtUtils.h"
#include "string_format.h"
#include "ui_shared/BootablesProcesses.h"
#include "ui_shared/CompatibilityReport.h"
#ifdef HAS_AMAZON_S3
#include "S3FileBrowser.h"
#include "s3stream/S3ObjectStream.h"
#include "ui_shared/AmazonS3Utils.h"
#endif

#define PREF_LIBRARY_SORT "ui.library.sort"
#define PREF_LIBRARY_COVER_WIDTH "ui.library.coverwidth"
//From before, when several types could be chosen
#define PREF_LIBRARY_TYPE "ui.filterbootabletype"

enum
{
	COVER_WIDTH_MIN = 100,
	COVER_WIDTH_MAX = 240,
	COVER_WIDTH_DEFAULT = 150,
};

static const int ALL_TYPES = BootableUtils::PS2_DISC | BootableUtils::PS2_ARCADE | BootableUtils::PS2_ELF;

//Arcade machines are always there, whether or not their files are
static const int OWN_TYPES = BootableUtils::PS2_DISC | BootableUtils::PS2_ELF;

static QPushButton* MakeButton(const QString& text, const char* name, bool primary = false)
{
	auto button = new QPushButton(text);
	button->setObjectName(name);
	button->setProperty("primary", primary);
	return button;
}

static QLabel* MakeCenteredText(const QString& text, bool muted, qreal scale = 1)
{
	auto label = new QLabel(text);
	label->setAlignment(Qt::AlignCenter);
	label->setWordWrap(true);
	label->setProperty("muted", muted);
	auto font = label->font();
	font.setPointSizeF(font.pointSizeF() * scale);
	font.setBold(scale > 1);
	label->setFont(font);
	return label;
}

//Undoes what a scan shouldn't have done, on the thread that scans
static void CleanUpLibrary()
{
	auto& database = BootablesDb::CClient::GetInstance();
	for(const auto& path : LibraryFolders::GetRemovedFiles())
	{
		database.UnregisterBootable(QStringToPath(path));
	}

	//The same file under two spellings: keep the first, which may have a title
	std::map<fs::path, BootablesDb::Bootable> games;
	for(const auto& game : database.GetBootables())
	{
		if(!game.path.has_parent_path() || LibraryFolders::IsRemote(game.path)) continue;
		auto [first, isNew] = games.emplace(LibraryFolders::NormalizePath(game.path), game);
		if(isNew) continue;
		if(game.lastBootedTime > first->second.lastBootedTime)
		{
			database.SetLastBootedTime(first->second.path, game.lastBootedTime);
			first->second.lastBootedTime = game.lastBootedTime;
		}
		database.UnregisterBootable(game.path);
	}
}

LibraryView::LibraryView(QWidget* parent)
    : QWidget(parent)
    , m_continuationChecker(new CContinuationChecker(this))
{
	auto& config = CAppConfig::GetInstance();
	LibraryFolders::RegisterPreferences();
	config.RegisterPreferenceInteger(PREF_LIBRARY_SORT, LibraryProxyModel::SORT_TITLE);
	config.RegisterPreferenceInteger(PREF_LIBRARY_COVER_WIDTH, COVER_WIDTH_DEFAULT);
	config.RegisterPreferenceInteger(PREF_LIBRARY_TYPE, ALL_TYPES);

	setAttribute(Qt::WA_StyledBackground);
	setStyleSheet(LibraryTheme::GetLibraryStyleSheet());
	setAcceptDrops(true);

	m_covers = new CoverCache(this);
	m_model = new LibraryModel(this);
	m_proxyModel = new LibraryProxyModel(m_model, this);
	CreateGameMenu();

	auto topBar = CreateTopBar();
	m_loadedGameBar = CreateLoadedGameBar();
	m_progress = new QProgressBar();
	m_progress->setRange(0, 0);
	m_progress->setTextVisible(false);
	m_pages = new QStackedWidget();
	m_pages->insertWidget(PAGE_GAMES, CreateGamesPage());
	m_pages->insertWidget(PAGE_EMPTY, CreateEmptyPage());
	m_pages->insertWidget(PAGE_NO_MATCH, CreateNoMatchPage());
	m_details = new LibraryDetails(m_covers, m_gameMenu);

	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(m_loadedGameBar);
	layout->addWidget(topBar);
	layout->addWidget(m_progress);
	auto contentLayout = new QHBoxLayout();
	contentLayout->setSpacing(0);
	contentLayout->addWidget(m_pages, 1);
	contentLayout->addWidget(m_details);
	layout->addLayout(contentLayout, 1);
	SetLoadedGame(QString());
	SetProcessing(false);

	//Only once they're all there
	m_search->installEventFilter(this);
	m_games->installEventFilter(this);
	m_games->viewport()->installEventFilter(this);

	connect(m_details, &LibraryDetails::PlayClicked, this, &LibraryView::PlaySelectedGame);
	connect(m_details, &LibraryDetails::ContinueClicked, this, &LibraryView::ContinueSelectedGame);
	connect(m_details, &LibraryDetails::SettingsClicked, m_settingsAction, &QAction::trigger);
	connect(m_covers, &CoverCache::CoverLoaded, m_games->viewport(), QOverload<>::of(&QWidget::update));

	auto searchShortcut = new QShortcut(QKeySequence::Find, this);
	connect(searchShortcut, &QShortcut::activated, this, [this]() {
		m_search->setFocus();
		m_search->selectAll();
	});

	Reload();
	//Enter then plays the last game again
	time_t lastTime = 0;
	for(int row = 0; row < m_model->rowCount(); row++)
	{
		const auto& game = m_model->GetGame(row);
		if(game.lastBootedTime <= lastTime) continue;
		lastTime = game.lastBootedTime;
		m_selectedPath = game.path;
	}
	UpdateFilter();
}

LibraryView::~LibraryView()
{
	//Waits for the work on other threads, which uses this object
	delete m_continuationChecker;
}

QWidget* LibraryView::CreateTopBar()
{
	auto& config = CAppConfig::GetInstance();
	auto bar = new QWidget();
	bar->setObjectName("topBar");
	bar->setAttribute(Qt::WA_StyledBackground);

	m_search = new QLineEdit();
	m_search->setObjectName("search");
	m_search->setPlaceholderText(tr("Search games"));
	m_search->setAccessibleName(tr("Search games"));
	m_search->setClearButtonEnabled(true);
	connect(m_search, &QLineEdit::textChanged, this, &LibraryView::UpdateFilter);

	auto sort = new QComboBox();
	sort->setObjectName("sort");
	sort->setAccessibleName(tr("Sort by"));
	sort->addItem(tr("Title"), LibraryProxyModel::SORT_TITLE);
	sort->addItem(tr("Last played"), LibraryProxyModel::SORT_PLAYED);
	sort->addItem(tr("Newest"), LibraryProxyModel::SORT_ADDED);
	sort->setToolTip(tr("The order of the games"));
	sort->setCurrentIndex(qMax(0, sort->findData(config.GetPreferenceInteger(PREF_LIBRARY_SORT))));
	auto applySort = [this, sort]() {
		m_proxyModel->SetSort(static_cast<LibraryProxyModel::SORT>(sort->currentData().toInt()));
	};
	applySort();
	connect(sort, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, sort, applySort]() {
		CAppConfig::GetInstance().SetPreferenceInteger(PREF_LIBRARY_SORT, sort->currentData().toInt());
		applySort();
		m_games->scrollTo(m_games->currentIndex());
	});

	m_states = new QComboBox();
	m_states->setObjectName("states");
	m_states->setAccessibleName(tr("Compatibility"));
	m_states->setToolTip(tr("How well games are known to run"));
	m_states->addItem(tr("Any compatibility"), QString());
	for(const auto& state : BootablesDb::CClient::GetInstance().GetStates())
	{
		auto name = QString::fromStdString(state.name);
		m_states->addItem(name.startsWith("state-") ? name.mid(6) : name, name);
	}
	m_states->setVisible(m_states->count() > 1);
	connect(m_states, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &LibraryView::UpdateFilter);

	m_refreshButton = MakeButton(tr("Refresh"), "refresh");
	m_refreshButton->setToolTip(tr("Look for new games, titles and covers"));
	connect(m_refreshButton, &QPushButton::clicked, this, &LibraryView::Refresh);

	m_addButton = MakeButton(tr("Add Games"), "add", true);
	auto addMenu = new QMenu(m_addButton);
	addMenu->addAction(tr("Add a Folder..."), this, &LibraryView::ChooseFolder);
	addMenu->addAction(tr("Add Files..."), this, &LibraryView::ChooseFiles);
#ifdef HAS_AMAZON_S3
	if(S3FileBrowser::IsAvailable())
	{
		addMenu->addAction(tr("Add an Amazon S3 Bucket..."), this, &LibraryView::ScanS3Bucket);
	}
#endif
	addMenu->addSeparator();
	m_foldersMenu = addMenu->addMenu(tr("Folders"));
	connect(addMenu, &QMenu::aboutToShow, this, &LibraryView::ShowFoldersMenu);
	m_addButton->setMenu(addMenu);

	auto firstRow = new QHBoxLayout();
	firstRow->setSpacing(8);
	firstRow->addWidget(m_search, 1);
	firstRow->addWidget(m_refreshButton);
	firstRow->addWidget(m_addButton);

	auto secondRow = new QHBoxLayout();
	secondRow->setSpacing(4);
	m_tabs = new QButtonGroup(this);
	auto addTab = [&](const char* name, int types) {
		auto tab = MakeButton(QString(), name);
		tab->setProperty("tab", true);
		tab->setCheckable(true);
		m_tabs->addButton(tab, types);
		secondRow->addWidget(tab);
	};
	addTab("tabAll", ALL_TYPES);
	addTab("tabDiscs", BootableUtils::PS2_DISC);
	addTab("tabArcade", BootableUtils::PS2_ARCADE);
	addTab("tabHomebrew", BootableUtils::PS2_ELF);
	auto tab = m_tabs->button(config.GetPreferenceInteger(PREF_LIBRARY_TYPE));
	(tab ? tab : m_tabs->button(ALL_TYPES))->setChecked(true);
	connect(m_tabs, QOverload<QAbstractButton*>::of(&QButtonGroup::buttonClicked), this, [this]() {
		CAppConfig::GetInstance().SetPreferenceInteger(PREF_LIBRARY_TYPE, GetTypeFilter());
		UpdateFilter();
	});
	secondRow->addStretch(1);
	secondRow->addWidget(m_states);
	auto sortLabel = new QLabel(tr("Sort by"));
	sortLabel->setProperty("muted", true);
	secondRow->addWidget(sortLabel);
	secondRow->addWidget(sort);
	secondRow->addSpacing(8);

	auto size = new QSlider(Qt::Horizontal);
	size->setObjectName("coverSize");
	size->setAccessibleName(tr("Size of the covers"));
	size->setToolTip(tr("Size of the covers"));
	size->setRange(COVER_WIDTH_MIN, COVER_WIDTH_MAX);
	size->setPageStep(20);
	size->setFixedWidth(100);
	size->setValue(config.GetPreferenceInteger(PREF_LIBRARY_COVER_WIDTH));
	connect(size, &QSlider::valueChanged, this, [this](int width) {
		CAppConfig::GetInstance().SetPreferenceInteger(PREF_LIBRARY_COVER_WIDTH, width);
		m_delegate->SetCoverWidth(width);
		UpdateGrid();
	});
	secondRow->addWidget(size);
	m_delegate = new LibraryDelegate(m_covers, m_proxyModel, m_model, this);
	m_delegate->SetCoverWidth(size->value());

	auto layout = new QVBoxLayout(bar);
	layout->setContentsMargins(16, 12, 16, 10);
	layout->setSpacing(10);
	layout->addLayout(firstRow);
	layout->addLayout(secondRow);
	return bar;
}

QWidget* LibraryView::CreateLoadedGameBar()
{
	auto bar = new QWidget();
	bar->setObjectName("nowPlaying");
	bar->setAttribute(Qt::WA_StyledBackground);
	m_loadedGameLabel = new QLabel();
	m_loadedGameLabel->setTextFormat(Qt::PlainText);
	m_loadedGameLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	auto button = MakeButton(tr("Return to Game"), "return", true);
	connect(button, &QPushButton::clicked, this, &LibraryView::ReturnRequested);
	auto layout = new QHBoxLayout(bar);
	layout->setContentsMargins(16, 8, 16, 8);
	layout->addWidget(m_loadedGameLabel, 1);
	layout->addWidget(button);
	return bar;
}

QWidget* LibraryView::CreateGamesPage()
{
	m_games = new QListView();
	m_games->setObjectName("games");
	m_games->setAccessibleName(tr("Games"));
	m_games->setViewMode(QListView::IconMode);
	m_games->setMovement(QListView::Static);
	m_games->setResizeMode(QListView::Adjust);
	m_games->setUniformItemSizes(true);
	m_games->setMouseTracking(true);
	m_games->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	m_games->verticalScrollBar()->setSingleStep(30);
	m_games->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	//Cells are as wide as the row allows: it mustn't change as they're placed
	m_games->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_games->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_games->setContextMenuPolicy(Qt::CustomContextMenu);
	m_games->setModel(m_proxyModel);
	m_games->setItemDelegate(m_delegate);

	connect(m_games->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index) {
		if(m_updating || !index.isValid()) return;
		m_selectedPath = m_model->GetGame(m_proxyModel->mapToSource(index).row()).path;
		UpdateDetails();
	});
	connect(m_games, &QListView::doubleClicked, this, &LibraryView::PlaySelectedGame);
	connect(m_games, &QListView::customContextMenuRequested, this, [this](const QPoint& position) {
		if(m_games->indexAt(position).isValid()) m_gameMenu->popup(m_games->viewport()->mapToGlobal(position));
	});
	return m_games;
}

QWidget* LibraryView::CreateEmptyPage()
{
	auto page = new QWidget();
	page->setObjectName("empty");
	page->setAttribute(Qt::WA_StyledBackground);
	auto icon = new QLabel();
	QPixmap pixmap(":/assets/app_icon.png");
	if(!pixmap.isNull())
	{
		pixmap = pixmap.scaledToWidth(qRound(96 * devicePixelRatioF()), Qt::SmoothTransformation);
		pixmap.setDevicePixelRatio(devicePixelRatioF());
		icon->setPixmap(pixmap);
	}
	icon->setAlignment(Qt::AlignCenter);

	auto folderButton = MakeButton(tr("Choose a Folder"), "emptyFolder", true);
	connect(folderButton, &QPushButton::clicked, this, &LibraryView::ChooseFolder);
	auto filesButton = MakeButton(tr("Choose Files"), "emptyFiles");
	connect(filesButton, &QPushButton::clicked, this, &LibraryView::ChooseFiles);
	auto biosButton = MakeButton(tr("Start the Console's Menu"), "emptyBios");
	biosButton->setToolTip(tr("Opens the menu of your own console's BIOS dump"));
	connect(biosButton, &QPushButton::clicked, this, &LibraryView::ConsoleBiosRequested);
	auto buttons = new QHBoxLayout();
	buttons->addStretch();
	for(auto button : {folderButton, filesButton, biosButton})
	{
		button->setMinimumHeight(40);
		buttons->addWidget(button);
	}
	buttons->addStretch();

	auto layout = new QVBoxLayout(page);
	layout->setContentsMargins(40, 40, 40, 40);
	layout->setSpacing(14);
	layout->addStretch();
	layout->addWidget(icon);
	layout->addWidget(MakeCenteredText(tr("Add your games"), false, 1.8));
	layout->addWidget(MakeCenteredText(tr("Choose the folder with your PlayStation 2 disc images (such as .iso, .chd, .cso or .cue)\nor homebrew programs (.elf). You can also drop them here."), true));
	layout->addSpacing(8);
	layout->addLayout(buttons);
	layout->addStretch();
	return page;
}

QWidget* LibraryView::CreateNoMatchPage()
{
	auto page = new QWidget();
	auto clearButton = MakeButton(tr("Show All Games"), "clearFilter");
	connect(clearButton, &QPushButton::clicked, this, [this]() {
		m_states->setCurrentIndex(0);
		m_tabs->button(ALL_TYPES)->click();
		m_search->clear();
	});
	auto layout = new QVBoxLayout(page);
	layout->setSpacing(14);
	layout->addStretch();
	layout->addWidget(MakeCenteredText(tr("No games here"), false, 1.4));
	layout->addWidget(MakeCenteredText(tr("Nothing in your library matches."), true));
	layout->addWidget(clearButton, 0, Qt::AlignCenter);
	layout->addStretch();
	return page;
}

void LibraryView::CreateGameMenu()
{
	m_gameMenu = new QMenu(this);
	auto addGameAction = [this](const QString& text, const char* name, std::function<void(const BootablesDb::Bootable&)> callback) {
		auto action = m_gameMenu->addAction(text);
		action->setObjectName(name);
		connect(action, &QAction::triggered, this, [this, callback]() {
			//A copy: the callback may change the library
			if(auto game = GetSelectedGame()) callback(BootablesDb::Bootable(*game));
		});
		return action;
	};
	auto playAction = addGameAction(tr("Play"), "playAction", [this](const auto&) { PlaySelectedGame(); });
	m_gameMenu->setDefaultAction(playAction);
	m_settingsAction = addGameAction(tr("Settings for This Game..."), "settingsAction", [this](const auto& game) { emit SettingsRequested(game); });
	m_openFolderAction = addGameAction(tr("Open the File's Folder"), "openFolderAction", [this](const auto&) { OpenSelectedGameFolder(); });
	m_gameMenu->addSeparator();
	addGameAction(tr("Choose a Cover..."), "coverAction", [this](const auto&) { ChooseCover(); });
	m_removeCoverAction = addGameAction(tr("Remove the Chosen Cover"), "removeCoverAction", [this](const auto& game) {
		m_covers->RemoveCustomCover(game);
		UpdateDetails();
	});
	m_gameMenu->addSeparator();
	m_trackerAction = addGameAction(tr("Look Up on Compatibility Tracker"), "trackerAction", [](const auto& game) {
		QDesktopServices::openUrl(QUrl(QString::fromStdString(CompatibilityReport::GetTrackerUrl(game.discId))));
	});
	addGameAction(tr("Compatibility Report..."), "reportAction", [this](const auto& game) { emit ReportRequested(game); });
	m_gameMenu->addSeparator();
	m_removeAction = addGameAction(tr("Remove from Library"), "removeAction", [this](const auto&) { RemoveSelectedGame(); });
}

void LibraryView::Reload()
{
	int scroll = m_games->verticalScrollBar()->value();
	m_updating = true;
	m_model->SetGames(BootablesDb::CClient::GetInstance().GetBootables());
	m_updating = false;
	if(!m_processing)
	{
		//Those that came back, because they were played, are here to stay
		for(const auto& path : LibraryFolders::GetRemovedFiles())
		{
			if(m_model->FindGame(QStringToPath(path)) >= 0) LibraryFolders::ForgetRemovedFiles(path);
		}
	}
	const std::pair<int, QString> tabs[] =
	    {
	        {ALL_TYPES, tr("All")},
	        {BootableUtils::PS2_DISC, tr("Discs")},
	        {BootableUtils::PS2_ARCADE, tr("Arcade")},
	        {BootableUtils::PS2_ELF, tr("Homebrew")},
	    };
	for(const auto& [types, name] : tabs)
	{
		m_tabs->button(types)->setText(QString("%1  %2").arg(name).arg(m_model->CountGames(types)));
	}
	UpdateFilter();
	m_games->verticalScrollBar()->setValue(scroll);
}

int LibraryView::GetTypeFilter() const
{
	return m_tabs->checkedId();
}

void LibraryView::UpdateFilter()
{
	m_updating = true;
	m_proxyModel->SetFilter(m_search->text(), GetTypeFilter(), m_states->currentData().toString());
	SelectGame(m_selectedPath);
	m_updating = false;
	UpdatePage();
}

void LibraryView::SelectGame(const fs::path& path)
{
	int row = m_model->FindGame(path);
	auto index = (row >= 0) ? m_proxyModel->mapFromSource(m_model->index(row)) : QModelIndex();
	if(!index.isValid()) index = m_proxyModel->index(0, 0);
	m_games->setCurrentIndex(index);
}

const BootablesDb::Bootable* LibraryView::GetSelectedGame() const
{
	auto index = m_proxyModel->mapToSource(m_games->currentIndex());
	return index.isValid() ? &m_model->GetGame(index.row()) : nullptr;
}

void LibraryView::UpdatePage()
{
	int page = PAGE_GAMES;
	if(m_proxyModel->rowCount() == 0) page = PAGE_NO_MATCH;
	bool unfiltered = m_search->text().isEmpty() && (GetTypeFilter() == ALL_TYPES) && m_states->currentData().toString().isEmpty();
	if(unfiltered && (m_model->CountGames(OWN_TYPES) == 0)) page = PAGE_EMPTY;
	m_pages->setCurrentIndex(page);
	UpdateDetails();
	UpdateGrid();
}

void LibraryView::UpdateDetails()
{
	auto game = GetSelectedGame();
	m_details->setVisible(game && (m_pages->currentIndex() == PAGE_GAMES));
	if(!game) return;
	m_trackerAction->setEnabled(!game->discId.empty());
	m_removeCoverAction->setVisible(CoverCache::HasCustomCover(*game));
	bool hasFile = game->path.has_parent_path() && !LibraryFolders::IsRemote(game->path);
	m_openFolderAction->setEnabled(hasFile);
	//Arcade machines come with Play, and would come back
	m_removeAction->setEnabled(!m_processing && (game->bootableType != BootableUtils::PS2_ARCADE));
	m_settingsAction->setEnabled(game->bootableType != BootableUtils::PS2_ARCADE);
	if(m_details->isVisible() || !isVisible()) m_details->ShowGame(*game, !m_loadedPath.empty() && (game->path == m_loadedPath));
}

void LibraryView::UpdateGrid()
{
	auto cell = m_delegate->GetCellSize(m_games->font());
	int width = m_games->viewport()->width() - 2;
	int columns = qMax(1, width / cell.width());
	cell.setWidth(qMax(cell.width(), width / columns));
	if(cell != m_games->gridSize()) m_games->setGridSize(cell);
}

void LibraryView::PlaySelectedGame()
{
	auto game = GetSelectedGame();
	if(!game) return;
	//Also when a search selected it
	m_selectedPath = game->path;
	emit PlayRequested(BootablesDb::Bootable(*game));
}

void LibraryView::ContinueSelectedGame()
{
	int slot = m_details->GetLastStateSlot();
	auto game = GetSelectedGame();
	if(!game || (slot < 0)) return;
	m_selectedPath = game->path;
	emit ContinueRequested(BootablesDb::Bootable(*game), slot);
}

void LibraryView::OpenSelectedGameFolder()
{
	auto game = GetSelectedGame();
	if(!game) return;
	QDesktopServices::openUrl(QUrl::fromLocalFile(PathToQString(game->path.parent_path())));
}

void LibraryView::RemoveSelectedGame()
{
	auto game = GetSelectedGame();
	if(!game || m_processing) return;
	auto title = LibraryModel::MakeTitle(*game);
	auto path = game->path;
	//The next one takes its place
	int row = m_games->currentIndex().row();
	auto neighbor = m_proxyModel->index((row + 1 < m_proxyModel->rowCount()) ? (row + 1) : (row - 1), 0);
	m_selectedPath = neighbor.isValid() ? m_model->GetGame(m_proxyModel->mapToSource(neighbor).row()).path : fs::path();

	BootablesDb::CClient::GetInstance().UnregisterBootable(path);
	Reload();
	LibraryFolders::AddRemovedFile(PathToQString(path));
	emit Message(tr("Removed '%1' from the library. Its file is still there.").arg(title));
}

void LibraryView::SetLoadedGame(const QString& name, const fs::path& path)
{
	m_loadedPath = path;
	UpdateDetails();
	m_loadedGameLabel->setText(tr("%1 is paused").arg(name));
	m_loadedGameBar->setVisible(!name.isEmpty());
}

bool LibraryView::IsProcessing() const
{
	return m_processing;
}

void LibraryView::SetProcessing(bool processing)
{
	m_processing = processing;
	m_addButton->setEnabled(!processing);
	m_refreshButton->setEnabled(!processing);
	m_progress->setVisible(processing);
	UpdateDetails();
}

void LibraryView::RunJob(std::function<QString()> job)
{
	if(m_processing)
	{
		emit Message(tr("Still looking for games. Try again in a moment."));
		return;
	}
	SetProcessing(true);
	auto future = std::async(std::launch::async, [job = std::move(job)]() {
		try
		{
			return job();
		}
		catch(const std::exception& exception)
		{
			return tr("Couldn't update the library: %1").arg(QString::fromUtf8(exception.what()));
		}
	});
	m_continuationChecker->GetContinuationManager().Register(std::move(future), [this](const QString& message) {
		m_covers->ForgetMissing();
		Reload();
		SetProcessing(false);
		emit Message(message);
	});
}

void LibraryView::Refresh()
{
	UpdateFrom({});
}

void LibraryView::UpdateFrom(const std::vector<fs::path>& files)
{
	std::vector<fs::path> folders;
	for(const auto& folder : LibraryFolders::GetFolders())
		folders.push_back(QStringToPath(folder));
	RunJob([this, folders, files]() {
		auto countGames = []() { return BootablesDb::CClient::GetInstance().GetBootables().size(); };
		auto oldCount = countGames();
		for(const auto& file : files)
		{
			if(DoesBootableExist(file)) TryRegisterBootable(file);
		}
		LIBRARY_UPDATE update;
		for(const auto& folder : folders)
		{
			//It can be on a drive that isn't connected
			std::error_code error;
			if(fs::is_directory(folder, error)) update.appRoots.push_back(folder);
		}
		update.fetchCovers = true;
		update.onProgress = [this](LIBRARY_UPDATE::STEP step, const fs::path& path) {
			switch(step)
			{
			case LIBRARY_UPDATE::STEP::SCANNING:
				emit Message(tr("Looking for games in '%1'...").arg(PathToQString(path)));
				break;
			case LIBRARY_UPDATE::STEP::FETCHING_TITLES:
				//The scan is over
				CleanUpLibrary();
				emit Message(tr("Looking up the games' titles..."));
				break;
			case LIBRARY_UPDATE::STEP::FETCHING_COVERS:
				emit Message(tr("Downloading covers..."));
				break;
			default:
				break;
			}
		};
		UpdateLibrary(update);
		auto newCount = countGames();
		return (newCount > oldCount) ? tr("Found %n new game(s).", nullptr, static_cast<int>(newCount - oldCount)) : tr("The library is up to date.");
	});
}

void LibraryView::AddFolder(const fs::path& path)
{
	auto folder = LibraryFolders::NormalizePath(path);
	if(!m_processing)
	{
		LibraryFolders::AddFolder(PathToQString(folder));
		LibraryFolders::ForgetRemovedFiles(PathToQString(folder));
	}
	Refresh();
}

void LibraryView::AddFiles(const std::vector<fs::path>& paths)
{
	std::vector<fs::path> files;
	for(const auto& path : paths)
	{
		files.push_back(LibraryFolders::NormalizePath(path));
		if(!m_processing) LibraryFolders::ForgetRemovedFiles(PathToQString(files.back()));
	}
	if(files.empty()) return;
	if(!m_processing) m_selectedPath = files.front();
	RunJob([this, files]() {
		QStringList failed;
		for(const auto& file : files)
		{
			emit Message(tr("Reading '%1'...").arg(PathToQString(file.filename())));
			if(DoesBootableExist(file) && (TryRegisterBootable(file) || BootablesDb::CClient::GetInstance().BootableExists(file))) continue;
			failed.append(PathToQString(file.filename()));
		}
		CleanUpLibrary();
		emit Message(tr("Looking up the games' titles..."));
		FetchGameTitles();
		FetchGameCovers();
		return failed.isEmpty() ? tr("Added to the library.") : tr("Not a PlayStation 2 game, or it can't be read: %1").arg(failed.join(", "));
	});
}

void LibraryView::ChooseFolder()
{
	//Dialogs belong to the window: here, they'd get this page's colors
	auto folder = QFileDialog::getExistingDirectory(window(), tr("Choose a Folder with Games"));
	if(!folder.isEmpty()) AddFolder(QStringToPath(folder));
}

void LibraryView::ChooseFiles()
{
	auto filter = QtUtils::GetDiscImageFormatsFilter();
	filter += ";;" + tr("ELF files (*.elf)") + ";;" + tr("All files (*)");
	std::vector<fs::path> paths;
	for(const auto& file : QFileDialog::getOpenFileNames(window(), tr("Choose Games"), QString(), filter))
		paths.push_back(QStringToPath(file));
	AddFiles(paths);
}

void LibraryView::ChooseCover()
{
	auto selectedGame = GetSelectedGame();
	if(!selectedGame) return;
	//The library may change while the dialog is open
	auto game = *selectedGame;
	QStringList patterns;
	for(const auto& format : QImageReader::supportedImageFormats())
		patterns.append("*." + QString::fromLatin1(format));
	auto filter = tr("Pictures (%1)").arg(patterns.join(' '));
	auto picture = QFileDialog::getOpenFileName(window(), tr("Choose a Cover"), QString(), filter);
	if(picture.isEmpty()) return;
	bool changed = m_covers->SetCustomCover(game, picture);
	UpdateDetails();
	emit Message(changed ? tr("Changed the cover.") : tr("Couldn't use this picture as a cover."));
}

void LibraryView::ShowFoldersMenu()
{
	m_foldersMenu->clear();
	auto folders = LibraryFolders::GetFolders();
	m_foldersMenu->setEnabled(!folders.isEmpty());
	for(const auto& folder : folders)
	{
		auto folderMenu = m_foldersMenu->addMenu(QString(folder).replace('&', "&&"));
		folderMenu->addAction(tr("Open"), this, [folder]() { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
		folderMenu->addAction(tr("Remove from Library..."), this, [this, folder]() { ForgetFolder(folder); });
	}
}

void LibraryView::ForgetFolder(const QString& folder)
{
	auto answer = QMessageBox::question(window(), tr("Remove from Library"),
	                                    tr("Remove '%1' and its games from the library?\nTheir files stay where they are.").arg(folder));
	if((answer != QMessageBox::Yes) || m_processing) return;
	LibraryFolders::RemoveFolder(folder);
	auto& database = BootablesDb::CClient::GetInstance();
	for(const auto& game : database.GetBootables())
	{
		if(LibraryFolders::IsInside(PathToQString(LibraryFolders::NormalizePath(game.path)), folder)) database.UnregisterBootable(game.path);
	}
	Reload();
}

void LibraryView::ScanS3Bucket()
{
#ifdef HAS_AMAZON_S3
	bool accepted = false;
	auto bucketName = QInputDialog::getText(window(), tr("Add an Amazon S3 Bucket"), tr("Name of the bucket:"), QLineEdit::Normal,
	                                        QString::fromUtf8(CAppConfig::GetInstance().GetPreferenceString("s3.filebrowser.bucketname")), &accepted)
	                      .toStdString();
	if(!accepted || bucketName.empty()) return;
	RunJob([this, bucketName]() {
		emit Message(tr("Reading the bucket's list of files..."));
		auto credentials = CS3ObjectStream::CConfig::GetInstance().GetCredentials();
		auto objects = AmazonS3Utils::GetListObjects(credentials, bucketName).objects;
		int position = 0, added = 0;
		for(const auto& item : objects)
		{
			auto path = string_format("//s3/%s/%s", bucketName.c_str(), item.key.c_str());
			emit Message(tr("Reading '%1' (%2 of %3)...").arg(QString::fromStdString(path)).arg(++position).arg(objects.size()));
			if(TryRegisterBootable(path)) added++;
		}
		return tr("Found %n new game(s).", nullptr, added);
	});
#endif
}

void LibraryView::SetGamepads(CInputProviderSDL3* provider)
{
	if(!provider) return;
	m_gamepadProvider = provider;
	m_gamepad = new LibraryGamepad(provider, this);
	//Later: what this does can wait for the user, but the controllers are read
	//by the function that signals
	connect(m_gamepad, &LibraryGamepad::Pressed, this, &LibraryView::HandleGamepad, Qt::QueuedConnection);
}

static void PressKey(QWidget* widget, Qt::Key key)
{
	for(auto type : {QEvent::KeyPress, QEvent::KeyRelease})
	{
		QKeyEvent event(type, key, Qt::NoModifier);
		//Pressing it can close, and delete, what has the focus
		QPointer<QWidget> guard(widget);
		QApplication::sendEvent(widget, &event);
		if(!guard) return;
	}
}

void LibraryView::HandleGamepad(int menuKey)
{
	using MENU_KEY = LibraryGamepad::MENU_KEY;
	auto key = static_cast<MENU_KEY>(menuKey);
	//Not when the user is in another program
	if(QGuiApplication::applicationState() != Qt::ApplicationActive) return;

	static const std::map<MENU_KEY, Qt::Key> KEYS =
	    {
	        {MENU_KEY::UP, Qt::Key_Up},
	        {MENU_KEY::DOWN, Qt::Key_Down},
	        {MENU_KEY::LEFT, Qt::Key_Left},
	        {MENU_KEY::RIGHT, Qt::Key_Right},
	        {MENU_KEY::ACCEPT, Qt::Key_Return},
	        {MENU_KEY::BACK, Qt::Key_Escape},
	    };
	auto keyboardKey = KEYS.find(key);
	auto popup = QApplication::activePopupWidget();
	auto dialog = QApplication::activeModalWidget();
	if(popup || dialog)
	{
		//Other dialogs aren't made for this. The one that sets up controllers
		//mustn't react to them.
		bool usable = qobject_cast<QMenu*>(popup) || (!popup && qobject_cast<QMessageBox*>(dialog));
		if(!usable || !isVisible() || (keyboardKey == KEYS.end())) return;
		auto target = popup ? popup : (dialog->focusWidget() ? dialog->focusWidget() : dialog);
		PressKey(target, keyboardKey->second);
		return;
	}

	if(key == MENU_KEY::HOME)
	{
		emit HomePressed();
		return;
	}
	if(!isVisible()) return;
	ShowGamepadHint();
	switch(key)
	{
	case MENU_KEY::BACK:
		if(!m_loadedGameBar->isHidden()) emit ReturnRequested();
		break;
	case MENU_KEY::RESUME_STATE:
		if(m_details->isVisible()) ContinueSelectedGame();
		break;
	case MENU_KEY::MORE:
		if(!m_details->isVisible()) break;
		m_gameMenu->popup(m_games->viewport()->mapToGlobal(m_games->visualRect(m_games->currentIndex()).center()));
		//Ready to move from
		m_gameMenu->setActiveAction(m_gameMenu->actions().first());
		break;
	case MENU_KEY::PREVIOUS_TAB:
		ChangeTab(-1);
		break;
	case MENU_KEY::NEXT_TAB:
		ChangeTab(1);
		break;
	default:
		if(m_pages->currentIndex() != PAGE_GAMES) break;
		m_games->setFocus();
		PressKey(m_games, keyboardKey->second);
		break;
	}
}

void LibraryView::ShowGamepadHint()
{
	if(m_gamepadHintShown) return;
	m_gamepadHintShown = true;
	using MENU_KEY = LibraryGamepad::MENU_KEY;
	QStringList hints;
	auto add = [&](MENU_KEY key, const QString& text) {
		auto name = QString::fromStdString(m_gamepadProvider->GetMenuKeyName(m_gamepad->GetDeviceId(), key));
		if(!name.isEmpty()) hints.append(QString("%1: %2").arg(name, text));
	};
	add(MENU_KEY::ACCEPT, tr("play"));
	add(MENU_KEY::RESUME_STATE, tr("continue from the last save state"));
	add(MENU_KEY::MORE, tr("more"));
	add(MENU_KEY::BACK, tr("return to the game"));
	if(!hints.isEmpty()) emit Message(hints.join("    "));
}

void LibraryView::ChangeTab(int direction)
{
	auto tabs = m_tabs->buttons();
	auto index = tabs.indexOf(m_tabs->checkedButton()) + direction;
	if((index >= 0) && (index < tabs.size())) tabs.at(index)->click();
}

bool LibraryView::eventFilter(QObject* object, QEvent* event)
{
	if((object == m_games->viewport()) && (event->type() == QEvent::Resize))
	{
		UpdateGrid();
	}
	if((event->type() == QEvent::KeyPress) && ((object == m_games) || (object == m_search)))
	{
		auto keyEvent = static_cast<QKeyEvent*>(event);
		switch(keyEvent->key())
		{
		case Qt::Key_Return:
		case Qt::Key_Enter:
			//Held from closing a dialog, for example
			if(!keyEvent->isAutoRepeat() && (m_pages->currentIndex() == PAGE_GAMES)) PlaySelectedGame();
			return true;
		case Qt::Key_Down:
			if(object != m_search) break;
			m_games->setFocus();
			return true;
		case Qt::Key_Escape:
			if(m_search->text().isEmpty()) break;
			m_search->clear();
			m_games->setFocus();
			return true;
		case Qt::Key_Delete:
			if((object != m_games) || !m_removeAction->isEnabled()) break;
			m_removeAction->trigger();
			return true;
		default:
			break;
		}
	}
	return QWidget::eventFilter(object, event);
}

void LibraryView::showEvent(QShowEvent* event)
{
	QWidget::showEvent(event);
	//States may have been saved since
	UpdateDetails();
	m_games->setFocus();
	//Once the games have their places
	QMetaObject::invokeMethod(
	    this, [this]() { m_games->scrollTo(m_games->currentIndex()); }, Qt::QueuedConnection);
}

void LibraryView::SetDropping(bool dropping)
{
	for(auto widget : {static_cast<QWidget*>(m_games), m_pages->widget(PAGE_EMPTY)})
	{
		widget->setProperty("dropping", dropping);
		widget->style()->unpolish(widget);
		widget->style()->polish(widget);
	}
}

void LibraryView::dragEnterEvent(QDragEnterEvent* event)
{
	const auto urls = event->mimeData()->urls();
	if(std::none_of(urls.begin(), urls.end(), [](const QUrl& url) { return url.isLocalFile(); })) return;
	event->acceptProposedAction();
	SetDropping(true);
}

void LibraryView::dragLeaveEvent(QDragLeaveEvent*)
{
	SetDropping(false);
}

void LibraryView::dropEvent(QDropEvent* event)
{
	SetDropping(false);
	std::vector<fs::path> files, folders;
	for(const auto& url : event->mimeData()->urls())
	{
		if(!url.isLocalFile()) continue;
		auto path = QStringToPath(url.toLocalFile());
		std::error_code error;
		(fs::is_directory(path, error) ? folders : files).push_back(path);
	}
	event->acceptProposedAction();
	if(m_processing)
	{
		emit Message(tr("Still looking for games. Try again in a moment."));
		return;
	}
	if(folders.empty())
	{
		AddFiles(files);
		return;
	}
	for(const auto& folder : folders)
	{
		auto name = PathToQString(LibraryFolders::NormalizePath(folder));
		LibraryFolders::AddFolder(name);
		LibraryFolders::ForgetRemovedFiles(name);
	}
	//With those dropped along
	for(auto& file : files)
	{
		file = LibraryFolders::NormalizePath(file);
		LibraryFolders::ForgetRemovedFiles(PathToQString(file));
	}
	UpdateFrom(files);
}
