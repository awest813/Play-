#include "settingsdialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include "AppConfig.h"
#include "PreferenceDefs.h"
#include "SettingEditor.h"

#ifdef HAS_GSH_VULKAN
#include "gs/GSH_Vulkan/GSH_VulkanDeviceInfo.h"
#endif

using namespace Play;

static const int g_pageIconSize = 32;

//Styles may not have their icons in this size: centre what they have
static QIcon GetStandardIcon(const QWidget* widget, QStyle::StandardPixmap standardPixmap)
{
	auto source = widget->style()->standardIcon(standardPixmap).pixmap(g_pageIconSize, g_pageIconSize);
	QPixmap pixmap(g_pageIconSize, g_pageIconSize);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	auto size = source.size() / source.devicePixelRatio();
	painter.drawPixmap((g_pageIconSize - size.width()) / 2, (g_pageIconSize - size.height()) / 2, source);
	return QIcon(pixmap);
}

static QIcon GetPageIcon(const QWidget* widget, Settings::PAGE page)
{
	switch(page)
	{
	case Settings::PAGE::GENERAL:
		return QIcon(":/assets/general.png");
	case Settings::PAGE::VIDEO:
		return QIcon(":/assets/video.png");
	case Settings::PAGE::AUDIO:
		return QIcon(":/assets/music.png");
	case Settings::PAGE::EMULATION:
		return GetStandardIcon(widget, QStyle::SP_ComputerIcon);
	case Settings::PAGE::STORAGE:
		return GetStandardIcon(widget, QStyle::SP_DriveHDIcon);
	default:
		return GetStandardIcon(widget, QStyle::SP_MediaPlay);
	}
}

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent)
{
	setWindowTitle(tr("Settings"));

	auto layout = new QGridLayout(this);
	m_pageList = new QListWidget(this);
	m_pageList->setObjectName("pages");
	m_pageList->setIconSize(QSize(g_pageIconSize, g_pageIconSize));
	m_pageList->setFixedWidth(160);
	layout->addWidget(m_pageList, 0, 0, 2, 1);
	m_pages = new QStackedWidget(this);
	layout->addWidget(m_pages, 0, 1);
	auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons, 1, 1);
	layout->setColumnStretch(1, 1);

	for(auto page : Settings::GetPages())
	{
		auto form = AddPage(page);
		if(page == Settings::PAGE::VIDEO) AddRendererRows(form);
		if(page == Settings::PAGE::AUDIO) AddPreferenceCheckBox(form, PREFERENCE_AUDIO_ENABLEOUTPUT, tr("Enable audio output"));
		for(const auto& description : Settings::GetAll())
		{
			if(description.page != page) continue;
			if(description.platforms == Settings::PLATFORMS::NOT_DESKTOP) continue;
			AddSetting(form, description);
		}
		if(page == Settings::PAGE::GENERAL) AddPreferenceCheckBox(form, PREF_UI_SHOWEECPUUSAGE, tr("Show EE CPU usage"));
	}

	connect(m_pageList, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
	m_pageList->setCurrentRow(0);
	resize(760, 520);
}

SettingsDialog::~SettingsDialog()
{
	CAppConfig::GetInstance().Save();
}

QFormLayout* SettingsDialog::AddPage(Settings::PAGE page)
{
	m_pageList->addItem(new QListWidgetItem(GetPageIcon(this, page), tr(Settings::GetPageLabel(page))));

	auto scrollArea = new QScrollArea(m_pages);
	scrollArea->setWidgetResizable(true);
	auto content = new QWidget(scrollArea);
	auto form = new QFormLayout(content);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setRowWrapPolicy(QFormLayout::WrapLongRows);
	scrollArea->setWidget(content);
	m_pages->addWidget(scrollArea);
	return form;
}

void SettingsDialog::AddSetting(QFormLayout* form, const Settings::DESCRIPTION& description)
{
	const char* key = description.key;
	auto editor = new SettingEditor(description, tr(description.label), this);
	switch(description.type)
	{
	case Settings::TYPE::BOOLEAN:
		editor->SetValue(Settings::GetGlobalBoolean(key) ? 1 : 0);
		connect(editor, &SettingEditor::edited, this, [editor, key]() { Settings::SetGlobalBoolean(key, editor->GetValue() != 0); });
		form->addRow(editor);
		return;
	case Settings::TYPE::INTEGER:
		editor->SetValue(Settings::GetGlobalInteger(key));
		connect(editor, &SettingEditor::edited, this, [editor, key]() { Settings::SetGlobalInteger(key, editor->GetValue()); });
		break;
	case Settings::TYPE::PATH:
		editor->SetPath(Settings::GetGlobalPath(key));
		connect(editor, &SettingEditor::edited, this, [editor, key]() { Settings::SetGlobalPath(key, editor->GetPath()); });
		break;
	}
	form->addRow(tr(description.label), editor);
	form->labelForField(editor)->setToolTip(editor->toolTip());
}

void SettingsDialog::AddPreferenceCheckBox(QFormLayout* form, const char* preference, const QString& text)
{
	auto checkBox = new QCheckBox(text, this);
	checkBox->setObjectName(preference);
	checkBox->setChecked(CAppConfig::GetInstance().GetPreferenceBoolean(preference));
	connect(checkBox, &QCheckBox::toggled, this, [preference](bool checked) {
		CAppConfig::GetInstance().SetPreferenceBoolean(preference, checked);
	});
	form->addRow(checkBox);
}

void SettingsDialog::AddRendererRows(QFormLayout* form)
{
#ifdef HAS_GSH_VULKAN
	//Without a Vulkan device, OpenGL is used whatever the preference says
	auto devices = GSH_Vulkan::CDeviceInfo::GetInstance().GetAvailableDevices();
	if(devices.empty()) return;

	auto rendererComboBox = new QComboBox(this);
	rendererComboBox->setObjectName(PREF_VIDEO_GS_HANDLER);
	rendererComboBox->addItem("OpenGL", GS_HANDLER_OPENGL);
	rendererComboBox->addItem("Vulkan", GS_HANDLER_VULKAN);
	rendererComboBox->setCurrentIndex(rendererComboBox->findData(CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER)));
	connect(rendererComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [rendererComboBox](int index) {
		CAppConfig::GetInstance().SetPreferenceInteger(PREF_VIDEO_GS_HANDLER, rendererComboBox->itemData(index).toInt());
	});
	form->addRow(tr("Renderer"), rendererComboBox);

	auto deviceRow = new QWidget(this);
	auto deviceLayout = new QHBoxLayout(deviceRow);
	deviceLayout->setContentsMargins(0, 0, 0, 0);
	auto deviceComboBox = new QComboBox(deviceRow);
	auto selectedDevice = GSH_Vulkan::CDeviceInfo::GetInstance().GetSelectedDevice();
	for(const auto& device : devices)
	{
		deviceComboBox->addItem(QString::fromStdString(device.deviceName));
		if((selectedDevice.deviceId == device.deviceId) && (selectedDevice.vendorId == device.vendorId))
		{
			deviceComboBox->setCurrentIndex(deviceComboBox->count() - 1);
		}
	}
	connect(deviceComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [devices](int index) {
		if(index >= 0) GSH_Vulkan::CDeviceInfo::GetInstance().SetSelectedDevice(devices[index]);
	});
	deviceLayout->addWidget(deviceComboBox, 1);
	auto infoButton = new QPushButton(tr("Info..."), deviceRow);
	infoButton->setAutoDefault(false);
	connect(infoButton, &QPushButton::clicked, this, [this]() {
		QMessageBox::information(this, tr("Vulkan Device Info"), QString::fromStdString(GSH_Vulkan::CDeviceInfo::GetInstance().GetLog()));
	});
	deviceLayout->addWidget(infoButton);
	form->addRow(tr("Vulkan device"), deviceRow);
#endif
}
