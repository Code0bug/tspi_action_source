#ifndef SOFT_KEYBOARD_H
#define SOFT_KEYBOARD_H

#include <QWidget>
#include <QVector>

class QPushButton;

class SoftKeyboard : public QWidget
{
    Q_OBJECT
public:
    explicit SoftKeyboard(QWidget *parent = nullptr);

signals:
    void textEntered(const QString &text);
    void backspace();

protected:
    void hideEvent(QHideEvent *event) override;

private:
    void updateKeys();

    QPushButton *shift_;
    QPushButton *numbers_;
    QVector<QPushButton *> keys_;
};

#endif
