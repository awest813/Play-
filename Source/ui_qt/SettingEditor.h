#pragma once

#include <QString>
#include <QWidget>
#include "core/Settings.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

//The control for one setting, chosen from its description in the registry
//(core/Settings.h): a box to tick, a list, a number or a path. It holds a
//value and doesn't read or write the setting itself.
class SettingEditor : public QWidget
{
	Q_OBJECT

public:
	//The text goes next to a box to tick. Other controls don't show it.
	SettingEditor(const Play::Settings::DESCRIPTION&, const QString& checkBoxText, QWidget* parent = nullptr);

	const Play::Settings::DESCRIPTION& GetDescription() const;

	//Booleans are 0 or 1. A value that isn't among the choices, or is out of
	//range, is kept until the user picks another one.
	int32 GetValue() const;
	void SetValue(int32);
	fs::path GetPath() const;
	void SetPath(const fs::path&);

signals:
	//The user changed the value (SetValue and SetPath don't signal).
	void edited();

protected:
	bool eventFilter(QObject*, QEvent*) override;

private:
	void Browse();
	void OnEdited(int32);

	const Play::Settings::DESCRIPTION& m_description;
	int32 m_value = 0;
	QCheckBox* m_checkBox = nullptr;
	QComboBox* m_comboBox = nullptr;
	QSpinBox* m_spinBox = nullptr;
	QLineEdit* m_pathEdit = nullptr;
};
