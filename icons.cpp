// SPDX-License-Identifier: GPL-3.0-only
#include "widgets.hpp"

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
    }else if(name=="down"||name=="right"){
        if(name=="right")path({{9,6},{15,12},{9,18}});
        else path({{6,9},{12,15},{18,9}});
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
