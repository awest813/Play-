#include "SettingEditor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include "QStringUtils.h"

using namespace Play;

SettingEditor::SettingEditor(const Settings::DESCRIPTION& description, const QString& checkBoxText, QWidget* parent)
    : QWidget(parent)
    , m_description(description)
{
	auto layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);

	QWidget* control = nullptr;
	switch(description.type)
	{
	case Settings::TYPE::BOOLEAN:
		control = m_checkBox = new QCheckBox(checkBoxText, this);
		connect(m_checkBox, &QCheckBox::toggled, this, [this](bool checked) { OnEdited(checked ? 1 : 0); });
		break;
	case Settings::TYPE::INTEGER:
		if(!description.choices.empty())
		{
			control = m_comboBox = new QComboBox(this);
			for(const auto& choice : description.choices)
			{
				m_comboBox->addItem(tr(choice.label), choice.value);
			}
			connect(m_comboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
				if(index >= 0) OnEdited(m_comboBox->itemData(index).toInt());
			});
		}
		else
		{
			control = m_spinBox = new QSpinBox(this);
			m_spinBox->setRange(description.minimum, description.maximum);
			m_spinBox->setSingleStep(description.step);
			connect(m_spinBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int value) { OnEdited(value); });
		}
		//The wheel scrolls the page these are on, unless they were clicked first
		control->setFocusPolicy(Qt::StrongFocus);
		control->installEventFilter(this);
		break;
	case Settings::TYPE::PATH:
	{
		control = m_pathEdit = new QLineEdit(this);
		m_pathEdit->setReadOnly(true);
		m_pathEdit->setClearButtonEnabled(false);
		if(description.isFile)
		{
			m_pathEdit->setPlaceholderText(tr("Automatic"));
		}
		break;
	}
	}
	control->setObjectName(description.key);
	layout->addWidget(control, 1);

	if(m_pathEdit)
	{
		auto browseButton = new QPushButton(tr("Browse..."), this);
		browseButton->setAutoDefault(false);
		connect(browseButton, &QPushButton::clicked, this, &SettingEditor::Browse);
		layout->addWidget(browseButton);
		if(description.isFile)
		{
			auto clearButton = new QPushButton(tr("Clear"), this);
			clearButton->setAutoDefault(false);
			connect(clearButton, &QPushButton::clicked, this, [this]() {
				m_pathEdit->clear();
				emit edited();
			});
			layout->addWidget(clearButton);
		}
	}
	if(*description.help != 0)
	{
		setToolTip(tr(description.help));
	}
}

const Settings::DESCRIPTION& SettingEditor::GetDescription() const
{
	return m_description;
}

int32 SettingEditor::GetValue() const
{
	return m_value;
}

void SettingEditor::SetValue(int32 value)
{
	m_value = value;
	if(m_checkBox)
	{
		QSignalBlocker blocker(m_checkBox);
		m_checkBox->setChecked(value != 0);
	}
	else if(m_comboBox)
	{
		QSignalBlocker blocker(m_comboBox);
		m_comboBox->setCurrentIndex(m_comboBox->findData(value));
	}
	else if(m_spinBox)
	{
		QSignalBlocker blocker(m_spinBox);
		m_spinBox->setValue(value);
	}
}

fs::path SettingEditor::GetPath() const
{
	return m_pathEdit ? QStringToPath(m_pathEdit->text()) : fs::path();
}

void SettingEditor::SetPath(const fs::path& path)
{
	if(m_pathEdit) m_pathEdit->setText(PathToQString(path));
}

bool SettingEditor::eventFilter(QObject* object, QEvent* event)
{
	if((event->type() == QEvent::Wheel) && object->isWidgetType() && !static_cast<QWidget*>(object)->hasFocus())
	{
		event->ignore();
		return true;
	}
	return QWidget::eventFilter(object, event);
}

void SettingEditor::Browse()
{
	auto title = tr(m_description.label);
	QString path;
	if(m_description.isFile)
	{
		path = QFileDialog::getOpenFileName(this, title, m_pathEdit->text());
	}
	else
	{
		path = QFileDialog::getExistingDirectory(this, title, m_pathEdit->text(),
		                                         QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
	}
	if(path.isEmpty()) return;
	m_pathEdit->setText(path);
	emit edited();
}

void SettingEditor::OnEdited(int32 value)
{
	m_value = value;
	emit edited();
}
