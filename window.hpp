// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "chat.hpp"
#include "native/botstore.hpp"
void configure(QApplication &app);
void setTheme(QString name,QString accent);
class Window final : public QWidget {
    friend struct StoreCheck;
    QBoxLayout *layoutBox;
    QWidget *login,*savedRow;
    QCheckBox *content,*remember;
    QComboBox *choices;
    QLabel *note,*logo,*field,*hint;
    QPushButton *submit,*forget,*preview;
    void offline();
    botstore::Store store;
    bool busy=false;
    QAction *saveAction=nullptr;
    std::function<QNetworkAccessManager*()> testTransport;
    void showLogin(QString msg={},QString selected={});
    void selectLogin();
    void updateButtons();
    void setBusy(bool state,QString message={});
    void authenticate();
    void verify(QByteArray value,QString expected={});
    void offerSave();
    void confirmForget();
    void confirmLogout();
    void openChat();
    void changeEvent(QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
public:
    QLineEdit *token;
    Session *session=nullptr;
    Chat *chat=nullptr;
    Window();
    ~Window() override;
    void logout();
};
