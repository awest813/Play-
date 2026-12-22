#include "compatibilityreportdialog.h"
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>
#include "AppConfig.h"
#include "PreferenceDefs.h"

CompatibilityReportDialog::CompatibilityReportDialog(const CompatibilityReport::GAME& game, QWidget* parent)
    : QDialog(parent)
{
	setWindowTitle(tr("Compatibility Report"));

	auto renderer = CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER);
	m_report = QString::fromStdString(CompatibilityReport::Create(
	    game, {
	              {"Play! version", PLAY_VERSION},
	              {"System", (QSysInfo::prettyProductName() + ", " + QSysInfo::currentCpuArchitecture()).toStdString()},
	              {"Renderer", (renderer == GS_HANDLER_OPENGL) ? "OpenGL" : "Vulkan"},
	          }));

	auto layout = new QVBoxLayout(this);
	auto explanation = new QLabel(tr("Add this to the game's entry on the compatibility tracker, and say how the game runs. Nothing is sent from here."), this);
	explanation->setWordWrap(true);
	layout->addWidget(explanation);

	auto text = new QPlainTextEdit(m_report, this);
	text->setObjectName("report");
	text->setReadOnly(true);
	text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	layout->addWidget(text, 1);

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	auto trackerButton = buttons->addButton(tr("Open Tracker"), QDialogButtonBox::ActionRole);
	auto copyButton = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
	copyButton->setObjectName("copy");
	auto saveButton = buttons->addButton(tr("Save As..."), QDialogButtonBox::ActionRole);
	auto trackerUrl = QString::fromStdString(CompatibilityReport::GetTrackerUrl(game.discId));
	connect(trackerButton, &QPushButton::clicked, this, [trackerUrl]() { QDesktopServices::openUrl(QUrl(trackerUrl)); });
	connect(copyButton, &QPushButton::clicked, this, [this]() { QGuiApplication::clipboard()->setText(m_report); });
	connect(saveButton, &QPushButton::clicked, this, &CompatibilityReportDialog::Save);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
	resize(640, 480);
}

void CompatibilityReportDialog::Save()
{
	auto path = QFileDialog::getSaveFileName(this, tr("Save Report"), "report.txt", tr("Text files (*.txt)"));
	if(path.isEmpty()) return;
	auto contents = m_report.toUtf8();
	QSaveFile file(path);
	if(!file.open(QIODevice::WriteOnly) || (file.write(contents) != contents.size()) || !file.commit())
	{
		QMessageBox::critical(this, tr("Save Report"), tr("Could not save '%1': %2").arg(path, file.errorString()));
	}
}
