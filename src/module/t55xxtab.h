#ifndef T55XXTAB_H
#define T55XXTAB_H

#include "common/util.h"
#include <QWidget>

namespace Ui
{
class T55xxTab;
}

class T55xxTab : public QWidget
{
    Q_OBJECT

public:
    explicit T55xxTab(Util *addr, QWidget *parent = nullptr);
    ~T55xxTab();

    void setConfigMap(const QVariantMap& configMap);
    QString getEm410xId() const;
    void setEm410xId(const QString &id);
    QString getTargetChip() const;
    void setTargetChip(const QString &chip);
private slots:
    void on_Clone_EM410xReadButton_clicked();

    void on_Clone_EM410xCloneButton_clicked();

private:
    Ui::T55xxTab *ui;
    Util* util;
    QVariantMap configMap;

    void setGUIState(bool st);
    void setupAiBar();
signals:
    void setParentGUIState(bool st);
    void aiAssistRequested(const QString &prompt);
};

#endif // T55XXTAB_H
