// SPDX-License-Identifier: GPL-3.0-only
#include "widgets.hpp"

QPushButton *symbolButton(const QString &objectName,const QString &icon,const QString &title){
    auto b=new QPushButton;
    b->setObjectName(objectName);
    b->setProperty("iconOnly",true);
    b->setAutoDefault(false);
    b->setAccessibleName(title);
    b->setToolTip(title);
    b->setCursor(Qt::PointingHandCursor);
    b->setFixedSize(30,30);
    b->setIconSize({20,20});
    b->setIcon(symbolIcon(icon,QColor("#e4e8f1")));
    return b;
}

// A single stroke grid keeps controls legible at both sidebar sizes.
QIcon symbolIcon(const QString &name,const QColor &ink){
    const auto key="xc-line/"+name+ink.name();
    QPixmap pm;
    if(QPixmapCache::find(key,&pm))return QIcon(pm);
    pm=QPixmap(72,72);pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(3,3);p.setPen(QPen(ink,1.85,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    auto line=[&](int a,int b,int c,int d){p.drawLine(QPointF(a,b),QPointF(c,d));};
    auto path=[&](std::initializer_list<QPointF> points){
        QPainterPath q;auto i=points.begin();q.moveTo(*i++);
        while(i!=points.end())q.lineTo(*i++);
        p.drawPath(q);
    };
    if(name=="search"){
        p.drawEllipse(QPointF(10,10),6.7,6.7);line(15,15,21,21);
    }else if(name=="inbox"){
        p.drawRoundedRect(QRectF(3,5,18,14),3,3);
        path({{4,7},{12,13},{20,7}});
    }else if(name=="openDm"){
        QPainterPath bubble;
        bubble.moveTo(6,4);bubble.lineTo(18,4);bubble.quadTo(21,4,21,7);
        bubble.lineTo(21,15);bubble.quadTo(21,18,18,18);
        bubble.lineTo(11,18);bubble.lineTo(6,21);bubble.lineTo(6,18);
        bubble.quadTo(3,18,3,15);bubble.lineTo(3,7);bubble.quadTo(3,4,6,4);
        p.drawPath(bubble);
        line(9,11,15,11);line(12,8,12,14);
    }else if(name=="exit"){
        path({{10,4},{4,4},{4,20},{10,20}});
        line(9,12,21,12);path({{16,7},{21,12},{16,17}});
    }else if(name=="paperclip"){
        QPainterPath clip;
        clip.moveTo(20.5,10);clip.lineTo(11.6,18.9);
        clip.cubicTo(6.2,24.3,-1.5,16.6,3.9,11.2);
        clip.lineTo(12,3.1);clip.cubicTo(15.8,-0.7,21,4.5,17.2,8.3);
        clip.lineTo(9,16.5);clip.cubicTo(7.2,18.3,5,16.1,6.8,14.3);
        clip.lineTo(14,7.1);p.drawPath(clip);
    }else if(name=="original"){
        line(5,19,19,5);path({{8,5},{19,5},{19,16}});
    }else if(name=="latest"){
        line(12,4,12,16);path({{6,10},{12,16},{18,10}});line(5,20,19,20);
    }else if(name=="hash"){
        line(9,3,6,21);line(18,3,15,21);line(4,9,21,9);line(3,15,20,15);
    }else if(name=="pin"){
        path({{14,3},{21,10},{19,10},{14,15},{14,20},{4,10},{9,10},{14,5},{14,3}});
        line(9,15,3,21);
    }else if(name=="refresh"){
        p.drawArc(QRectF(4,4,16,16),42*16,283*16);path({{20,3},{20,8},{15,8}});
    }else if(name=="send"){
        path({{3,3},{22,12},{3,21},{6,12},{3,3}});line(6,12,14,12);
    }else if(name=="smile"||name=="plus"){
        p.drawEllipse(QPointF(12,12),9,9);
        if(name=="plus"){line(8,12,16,12);line(12,8,12,16);}
        else{
            p.drawArc(QRectF(7.5,7.5,9,9),218*16,104*16);
            p.setBrush(ink);p.setPen(Qt::NoPen);for(int x:{9,15})p.drawEllipse(QPointF(x,10),1.05,1.05);
        }
    }else if(name=="speaker"){
        path({{3,9},{7,9},{12,5},{12,19},{7,15},{3,15},{3,9}});
        p.drawArc(QRectF(9,7,8,10),-53*16,106*16);
        p.drawArc(QRectF(7,3,14,18),-50*16,100*16);
    }else if(name=="down"||name=="up"||name=="right"){
        if(name=="right")path({{9,6},{15,12},{9,18}});
        else if(name=="up")path({{6,15},{12,9},{18,15}});
        else path({{6,9},{12,15},{18,9}});
    }else if(name=="joinVoice"){
        QPainterPath phone;phone.moveTo(4,3);phone.lineTo(8,3);
        phone.lineTo(10,8);phone.lineTo(7.5,10.5);
        phone.quadTo(9,14,13.5,16.5);phone.lineTo(16,14);phone.lineTo(21,16);
        phone.lineTo(21,20);phone.quadTo(21,22,17,21);
        phone.cubicTo(11,20,4,13,3,7);phone.quadTo(2,3,4,3);
        p.fillPath(phone,ink);p.drawPath(phone);
    }else if(name=="moveVoice"){
        line(4,8,20,8);path({{16,4},{20,8},{16,12}});
        line(20,16,4,16);path({{8,12},{4,16},{8,20}});
    }else if(name=="mic"||name=="mute"){
        p.drawRoundedRect(QRectF(9,2,6,12),3,3);
        p.drawArc(QRectF(5,4,14,14),180*16,180*16);
        line(12,18,12,22);line(9,22,15,22);
    }else if(name=="headphones"||name=="deaf"){
        p.drawArc(QRectF(3,3,18,18),0,180*16);
        for(int x:{3,17})p.drawRoundedRect(QRectF(x,12,4,8),1.5,1.5);
    }else if(name=="leave"){
        QPainterPath t;t.moveTo(2,14);t.cubicTo(4,7,20,7,22,14);
        t.lineTo(19,17);t.lineTo(15.8,15.4);t.lineTo(15.4,12.7);
        t.quadTo(12,12,8.6,12.7);t.lineTo(8.2,15.4);t.lineTo(5,17);t.closeSubpath();
        p.fillPath(t,ink);p.drawPath(t);
    }else if(name=="people"){
        p.drawEllipse(QPointF(9,8),3.4,3.4);p.drawArc(QRectF(2,14,14,12),0,180*16);
        p.drawArc(QRectF(12,5,7,7),-65*16,143*16);p.drawArc(QRectF(10,14,12,12),0,69*16);
    }else if(name=="signal"){
        p.setBrush(ink);p.setPen(Qt::NoPen);
        for(int i=0;i<4;++i)p.drawRoundedRect(QRectF(2+5*i,16-4*i,3.2,5+4*i),0.8,0.8);
    }else if(name=="tune"){
        for(int y:{6,12,18}){
            int x=y==12?8:15;line(3,y,x-2,y);line(x+2,y,21,y);
            p.drawEllipse(QPointF(x,y),2.1,2.1);
        }
    }else if(name=="close"){
        line(6,6,18,18);line(6,18,18,6);
    }else if(name=="menu"){
        line(3,6,21,6);line(3,12,21,12);line(3,18,21,18);
    }
    if(name=="mute"||name=="deaf"){
        p.setPen(QPen(QColor("#24262c"),4,Qt::SolidLine,Qt::RoundCap));line(3,3,21,21);
        p.setPen(QPen(QColor("#ff8589"),2,Qt::SolidLine,Qt::RoundCap));line(3,3,21,21);
    }
    p.end();pm.setDevicePixelRatio(3);QPixmapCache::insert(key,pm);return QIcon(pm);
}
