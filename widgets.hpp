// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "client.hpp"
QBoxLayout *box(QWidget *parent=nullptr,bool horizontal=false,QMargins margins={},int gap=0);
QWidget *panel(QString name);
QLabel *label(QString text={},QString style={},bool wrap=false);
QLabel *singleLine(QString text,QString style);
QLabel *picture(QString name,int size);
QToolButton *tool(QString icon,QString title,int size=18);
QScrollArea *scrolling(QWidget *body);
QIcon symbolIcon(const QString &name,const QColor &colour=QColor("#bec3ce"));
QPushButton *symbolButton(const QString &objectName,const QString &icon,const QString &title);
QPixmap circle(int size,QString name,QString uid,QPixmap source={});
QIcon dot(QString status);
QString stamp(QString date);
void safeLink(QString value);
QString spoilerLink(int index);
QString searchableText(const QString &content);
void emojiPicker(QWidget *parent,QPoint pos,std::function<void(Obj)> pick);

QString emojiLabels(QString text);
class MessageText final : public QLabel {
    QStringList parts;
    QSet<int> opened;
    bool compact=false;
    void draw();
public:
    std::function<void(QString)> revealed;
    explicit MessageText(QString content,bool quote=false,QSet<int> expanded={});
    void resetSimple(QString content);
    QSet<int> expandedParts() const {return opened;}
    std::function<void()> jump;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool hides(QString url) const;
    bool hasSpoilers() const {return parts.size()>1;}
};
class Composer final : public QPlainTextEdit {
public:
    std::function<void()> submit,cancel;
    std::function<bool(QKeyEvent*)> complete;
    std::function<bool(const QMimeData*)> handlePaste;
    bool canInsertFromMimeData(const QMimeData *data) const override;
    void insertFromMimeData(const QMimeData *data) override;
    Composer();
    void keyPressEvent(QKeyEvent *e) override;
};
class Search final : public QLineEdit {
public:
    QListWidget *choices=nullptr;
    void keyPressEvent(QKeyEvent *event) override;
};
