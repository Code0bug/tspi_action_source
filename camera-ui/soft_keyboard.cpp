#include "soft_keyboard.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include <QVariant>

SoftKeyboard::SoftKeyboard(QWidget *parent)
    : QWidget(parent)
{
    setStyleSheet(QStringLiteral(
        "QPushButton { background: white; color: #202020; border: none;"
        " border-radius: 8px; font-size: 22px; }"
        "QPushButton:checked { background: #16724c; color: white; }"
        "QPushButton:pressed { background: #b8d9ca; }"
        "QPushButton:disabled { background: #ddd; color: #888; }"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto addRow = [layout]() {
        auto *row = new QHBoxLayout;
        row->setSpacing(5);
        layout->addLayout(row, 1);
        return row;
    };
    auto addKey = [this](QHBoxLayout *row, const QString &text, int stretch = 1) {
        auto *button = new QPushButton(text, this);
        button->setFocusPolicy(Qt::NoFocus);
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        button->setMinimumHeight(42);
        row->addWidget(button, stretch);
        return button;
    };

    for (int count : {10, 9, 7}) {
        auto *row = addRow();
        if (count == 7) {
            shift_ = addKey(row, QStringLiteral("大写"));
            shift_->setCheckable(true);
            connect(shift_, &QPushButton::toggled, this, &SoftKeyboard::updateKeys);
        }
        for (int i = 0; i < count; ++i) {
            auto *key = addKey(row, QString());
            keys_.append(key);
            connect(key, &QPushButton::clicked, this, [this, key]() {
                emit textEntered(key->property("character").toString());
            });
        }
        if (count == 7) {
            auto *erase = addKey(row, QStringLiteral("删除"));
            erase->setAutoRepeat(true);
            erase->setAutoRepeatDelay(450);
            erase->setAutoRepeatInterval(90);
            connect(erase, &QPushButton::clicked, this, &SoftKeyboard::backspace);
        }
    }

    auto *bottom = addRow();
    numbers_ = addKey(bottom, QStringLiteral("123"));
    numbers_->setCheckable(true);
    connect(numbers_, &QPushButton::toggled, this, [this]() {
        shift_->setChecked(false);
        updateKeys();
    });
    auto *space = addKey(bottom, QStringLiteral("空格"), 3);
    connect(space, &QPushButton::clicked, this, [this]() { emit textEntered(QStringLiteral(" ")); });
    auto *symbols = addKey(bottom, QStringLiteral("#+="));
    connect(symbols, &QPushButton::clicked, this, [this]() {
        numbers_->setChecked(true);
        shift_->setChecked(true);
    });
    updateKeys();
}

void SoftKeyboard::updateKeys()
{
    const bool numbers = numbers_->isChecked();
    const bool shift = shift_->isChecked();
    numbers_->setText(numbers ? QStringLiteral("ABC") : QStringLiteral("123"));
    shift_->setText(numbers ? (shift ? QStringLiteral("123") : QStringLiteral("#+="))
                            : (shift ? QStringLiteral("小写") : QStringLiteral("大写")));
    QString characters = QStringLiteral("qwertyuiopasdfghjklzxcvbnm");
    if (numbers) {
        characters = shift ? QStringLiteral(R"keys([]{}#%^*+=_\|~<>`@&.,?!'":)keys")
                           : QStringLiteral(R"keys(1234567890-/:;()$&@.,?!'"%)keys");
    } else if (shift) {
        characters = characters.toUpper();
    }
    Q_ASSERT(characters.size() == keys_.size());
    for (int i = 0; i < keys_.size(); ++i) {
        const QString character = characters.at(i);
        keys_[i]->setProperty("character", character);
        // QPushButton treats a single ampersand as a mnemonic.
        keys_[i]->setText(character == "&" ? QStringLiteral("&&") : character);
    }
}

void SoftKeyboard::hideEvent(QHideEvent *event)
{
    numbers_->setChecked(false);
    shift_->setChecked(false);
    QWidget::hideEvent(event);
}
