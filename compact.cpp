// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
#include "voice/controller.hpp"

void Chat::sizeServer(QToolButton *b) {
    b->setFixedSize(compactMode?QSize(48,42):QSize(72,56));
    b->setIconSize(compactMode?QSize(34,34):QSize(46,46));
    if(auto label=b->findChild<QLabel*>("badge"))
        label->setGeometry(compactMode?QRect(21,24,27,17):QRect(39,36,30,18));
}
void Chat::syncSidebar() {
    bool narrow=compactMode && width()<590;
    if(narrow!=autoFold) {autoFold=narrow;hiddenSide=narrow;}
    int size=compactMode?qBound(184,width()/4,218):260;
    if(middle->width()!=size) middle->setFixedWidth(size);
    rail->setVisible(!hiddenSide);middle->setVisible(!hiddenSide);
    sidebarToggle->setIcon(symbolIcon(hiddenSide?"menu":"right"));
    sidebarToggle->setToolTip(hiddenSide?"Show servers and channels":"Hide servers and channels");
    auto fit=[this](QLabel *label,const QString &text,int width) {
        label->setText(label->fontMetrics().elidedText(text,Qt::ElideRight,width));
    };
    if(!server.isEmpty())fit(serverName,servers.value(server),size-60);
    if(recipientId)recipientId->setPlaceholderText(compactMode?"User ID":"Discord user ID");
    if(voice)voice->fitSidebar();
    fit(profileNameLabel,display(me),size-76);
    fit(profileSub,compactMode && session->demo?QString("Offline"):profileTag,size-76);
    profileNameLabel->setToolTip(compactMode?display(me).toHtmlEscaped():QString());
    profileSub->setToolTip(compactMode?profileTag.toHtmlEscaped():QString());
}
void Chat::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if(compactMode)syncSidebar();else if(voice)voice->fitSidebar();
}
void Chat::setCompact(bool on,bool remember) {
    if(remember) {
        preferences.setValue("compactMode",on);
        // The command line is a launch override, never a forced preference.
        qApp->setProperty("compactOverride",false);
    }
    compactAction->setChecked(on);
    if(on==compactMode) return;
    // Capture the reading position before Qt changes the window or row geometry.
    QString anchor;
    int offset=0;
    if(!following || detached) for(const auto &m:std::as_const(rows)) {
        auto row=rendered.value(id(m));
        if(!row || !row->isVisible() || row->y()+row->height()<=bar()->value()) continue;
        anchor=id(m);offset=row->y()-bar()->value();break;
    }
    compactMode=on;
    autoFold=hiddenSide=false;
    window()->setMinimumSize(chatMinimumSize(window()->screen(),on));
    rail->setFixedWidth(on?52:76);
    home->setFixedSize(on?40:52,on?40:52);home->setIconSize(on?QSize(32,32):QSize(42,42));
    sidebarToggle->setVisible(on);
    syncSidebar();
    headerBox->setContentsMargins(on?QMargins(5,0,5,0):QMargins(15,0,12,0));
    headerBox->setSpacing(on?3:8);
    profileBox->setContentsMargins(on?QMargins(5,0,5,0):QMargins(11,0,14,0));
    profileBox->setSpacing(on?4:8);
    chatTitle->setFixedHeight(on?38:52);serverTitle->setFixedHeight(on?38:52);
    compose->setContentsMargins(on?QMargins(5,4,6,6):QMargins(16,8,16,16));
    channels->setIconSize(on?QSize(15,15):QSize(18,18));
    for(int i=0;i<channels->count();++i) channels->item(i)->setSizeHint({0,on?26:33});
    for(auto b:buttons) sizeServer(b);
    messages->setSpacing(rowGap());
    media->compact=on;
    metrics->setVisible(!on);
    dropSpares();
    if(rows.isEmpty()) return;
    media->stop();
    for(auto w:rendered) w->setProperty("rebuild",true);
    heights.clear();
    materialize(rows,!following,anchor,offset);
    if(findPanel->isVisible()) findMessages(false);
}
