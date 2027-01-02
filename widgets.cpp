// SPDX-License-Identifier: GPL-3.0-only
#include "widgets.hpp"
QBoxLayout *box(QWidget *parent,bool horizontal,QMargins margins,int gap) {
    auto layout=new QBoxLayout(horizontal?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom,parent);
    layout->setContentsMargins(margins);
    layout->setSpacing(gap);
    return layout;
}
QWidget *panel(QString name) {
    auto widget=new QWidget;
    widget->setObjectName(name);
    return widget;
}
QLabel *label(QString text,QString style,bool wrap) {
    auto l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(style);
    l->setWordWrap(wrap);
    l->setText(text);
    l->setMinimumWidth(0);
    l->setSizePolicy(wrap?QSizePolicy::Ignored:QSizePolicy::Preferred,QSizePolicy::Preferred);
    return l;
}
// Keep the complete plain text for accessibility and the tooltip. Only
// shorten the painted line, so expanding the sidebar restores it immediately.
QLabel *singleLine(QString text,QString style) {
    class Line final:public QLabel {
        void paintEvent(QPaintEvent *e) override {
            auto r=contentsRect();
            if(fontMetrics().horizontalAdvance(text())<=r.width())return QLabel::paintEvent(e);
            QPainter p(this);
            p.setPen(palette().color(foregroundRole()));
            p.drawText(r,alignment()|Qt::TextSingleLine,fontMetrics().elidedText(text(),Qt::ElideRight,r.width()));
        }
    };
    auto l=new Line;
    l->setObjectName(style);
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setMinimumWidth(0);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}
QLabel *picture(QString name,int size) {
    auto l=label();
    l->setFixedSize(size,size);
    l->setAlignment(Qt::AlignCenter);
    l->setPixmap(QPixmap(asset(name)).scaled(size,size,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    return l;
}
QToolButton *tool(QString icon,QString title,int size) {
    auto b=new QToolButton;
    b->setFixedSize(size+10,size+10);
    b->setAccessibleName(title);
    b->setToolTip(title.toHtmlEscaped());
    b->setCursor(Qt::PointingHandCursor);
    b->setIconSize({size,size});
    if(!icon.isEmpty()) b->setIcon(QIcon(asset(icon)));
    return b;
}
QScrollArea *scrolling(QWidget *body) {
    auto scroller=new QScrollArea;
    scroller->setWidgetResizable(true);
    scroller->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroller->setWidget(body);
    return scroller;
}
QPixmap circle(int size,QString name,QString uid,QPixmap source) {
    static const char *colours[]={"#5865f2","#3a829d","#996631","#9872ac","#468871","#b34f62","#65778d"};
    const auto colour=uid.toULongLong()%7;
    QString initials;
    QString key="xiscord:avatar:"+QString::number(size)+":";
    if(source.isNull()) {
        for(const auto &word:name.simplified().split(' ')) {
            initials+=word.left(1);
            if(initials.size()==2) break;
        }
        initials=initials.isEmpty()?"?":initials.toUpper();
        key+=QString::number(colour)+":"+initials;
    } else key+="image:"+QString::number(source.cacheKey());
    QPixmap pm;
    if(QPixmapCache::find(key,&pm)) return pm;
    pm=QPixmap(size,size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addEllipse(0,0,size,size);
    p.setClipPath(clip);
    if(!source.isNull()) p.drawPixmap(0,0,size,size,source);
    else {
        p.fillRect(pm.rect(),QColor(colours[colour]));
        auto font=p.font();
        font.setPixelSize(int(size*.39));
        font.setBold(true);
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(pm.rect(),Qt::AlignCenter,initials);
    }
    p.end();
    QPixmapCache::insert(key,pm);
    return pm;
}
QIcon dot(QString status) {
    static const QHash<QString,QColor> colours={{"online",QColor("#32c787")},{"idle",QColor("#faa61a")},
        {"dnd",QColor("#f0525c")},{"offline",QColor("#8b939f")},{"poll",QColor("#5795e7")}};
    if(!colours.contains(status)) return {};
    const auto key="xiscord:dot:"+status;
    QPixmap pm;
    if(QPixmapCache::find(key,&pm)) return QIcon(pm);
    pm=QPixmap(18,18);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(colours[status]);
    p.drawEllipse(3,3,12,12);
    if(status=="dnd") p.fillRect(6,8,6,2,QColor("#2f3136"));
    if(status=="offline") {p.setBrush(QColor("#2f3136"));p.drawEllipse(5,5,8,8);}
    p.end();
    QPixmapCache::insert(key,pm);
    return QIcon(pm);
}
QString stamp(QString date) {
    auto dt=QDateTime::fromString(date,Qt::ISODate).toLocalTime();
    return dt.toString(dt.date()==QDate::currentDate()?"'Today at' HH:mm":"dd/MM/yyyy HH:mm");
}
void safeLink(QString value) {
    if(qApp->property("microcordLab").toBool())return;
    QUrl u(value,QUrl::StrictMode);
    if(u.isValid() && u.scheme()=="https" && !u.host().isEmpty() && u.userInfo().isEmpty()) QDesktopServices::openUrl(u);
}
QString spoilerLink(int index) {
    return QString("<a href=\"spoiler:%1\" style=\"color:#ff696e;font-weight:bold;text-decoration:none\">[SPOILER]</a>").arg(index);
}
Composer::Composer() {
    setObjectName("composer");
    setAcceptDrops(false);
    setTabChangesFocus(true);
    setPlaceholderText("Message");
    setAccessibleName("Message");
    setToolTip("Enter to send, Shift+Enter for a new line, Esc to cancel a reply or attachment");
    document()->setDocumentMargin(0);
    setFixedHeight(28);
    connect(this,&QPlainTextEdit::textChanged,this,[this]{
        int lines=qBound(1,int(document()->documentLayout()->documentSize().height()),6);
        setFixedHeight(lines*fontMetrics().lineSpacing()+10);
    });
}
void Composer::keyPressEvent(QKeyEvent *e) {
    if(complete && complete(e)) return;
    if((e->key()==Qt::Key_Enter || e->key()==Qt::Key_Return) && !(e->modifiers()&Qt::ShiftModifier)) submit();
    else if(e->key()==Qt::Key_Escape) cancel();
    else QPlainTextEdit::keyPressEvent(e);
}
void Search::keyPressEvent(QKeyEvent *e) {
    if(choices && choices->count() && (e->key()==Qt::Key_Up || e->key()==Qt::Key_Down)) {
        int n=choices->count();
        choices->setCurrentRow((choices->currentRow()+(e->key()==Qt::Key_Down?1:-1)+n)%n);
    } else QLineEdit::keyPressEvent(e);
}
void emojiPicker(QWidget *parent,QPoint pos,std::function<void(Obj)> pick) {
    auto dialog=new QDialog(parent,Qt::Popup);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("emojiPicker");
    auto layout=box(dialog,false,{10,10,10,10},6);
    auto filter=new QLineEdit;
    filter->setPlaceholderText("Find emoji");
    layout->addWidget(filter);
    auto grid=new QGridLayout;
    grid->setSpacing(2);
    layout->addLayout(grid);
    QFile f(rootPath()+"/emoji.txt");
    f.open(QIODevice::ReadOnly);
    auto lines=QString::fromUtf8(f.readAll()).split('\n',Qt::SkipEmptyParts);
    QVector<QToolButton*> buttons;
    for(auto choice:lines) {
        QString symbol=choice.section(' ',0,0);
        auto button=tool({},choice,24);
        button->setObjectName("emoji");
        button->setText(symbol);
        buttons.append(button);
        QObject::connect(button,&QToolButton::clicked,dialog,[=]{dialog->close();pick({{"name",symbol}});});
    }
    auto update=[=](QString query){
        int j=0;
        for(int i=0;i<buttons.size();++i) {
            auto button=buttons[i];
            grid->removeWidget(button);
            bool show=lines[i].contains(query,Qt::CaseInsensitive);
            if(show) {grid->addWidget(button,j/8,j%8);++j;}
            button->setVisible(show);
        }
    };
    update({});
    QObject::connect(filter,&QLineEdit::textChanged,dialog,update);
    QObject::connect(filter,&QLineEdit::returnPressed,dialog,[=]{
        for(auto b:buttons) if(b->isVisible()) { b->click(); break; }
    });
    dialog->setFixedSize(dialog->sizeHint());
    auto rect=parent->screen()->availableGeometry();
    dialog->move(qBound(rect.left(),pos.x()-dialog->width(),qMax(rect.left(),rect.right()-dialog->width())),
                 qBound(rect.top(),pos.y()-dialog->height(),qMax(rect.top(),rect.bottom()-dialog->height())));
    dialog->show();
    filter->setFocus();
}
