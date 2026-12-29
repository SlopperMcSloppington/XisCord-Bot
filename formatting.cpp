// SPDX-License-Identifier: GPL-3.0-only
#include "media.hpp"

static QString escaped(QString s,bool code=false) {
    static const QRegularExpression runs(R"((\S{24})(?=\S))");
    s=s.replace(runs,"\\1\u200b").toHtmlEscaped();
    if(code) s.replace(' ',"&nbsp;").replace("\t","&nbsp;&nbsp;&nbsp;&nbsp;");
    return s.replace('\n',"<br>");
}
// Only these tokens can create HTML. Untrusted text is always escaped first.
static QString formatSpan(const QString &s,const QHash<QString,QString> &icons,bool compact,int depth) {
    static const QRegularExpression tokens(
        R"re(```([a-zA-Z0-9_+.-]{0,24}\n)?([\s\S]*?)```|`([^`\n]+)`|https://[^\s<>"\x00-\x1f]+|<a?:([A-Za-z0-9_]{1,32}):([0-9]{1,20})>|(\*\*\*|\*\*|__|~~|\*|_)(?=\S)([^\n]+?)(?<!\s)\6|^> ([^\n]+)|\\([*_~`\\]))re",
        QRegularExpression::MultilineOption);
    if(depth>4) return escaped(s);
    QString out;
    auto iter=tokens.globalMatch(s);
    int pos=0;
    while(iter.hasNext()) {
        auto m=iter.next();
        out+=escaped(s.mid(pos,m.capturedStart()-pos));
        pos=m.capturedEnd();
        if(m.capturedStart(2)>=0 || m.capturedStart(3)>=0) {
            bool block=m.capturedStart(2)>=0;
            QString code=m.captured(block?2:3);
            if(block && code.endsWith('\n')) code.chop(1);
            if(compact) code.replace('\n',' ');
            QString text="<span style=\"background-color:#202225;color:#edf0f5;font-family:monospace\">"+escaped(code,true)+"</span>";
            out+=block && !compact?"<div style=\"background-color:#202225;margin-top:4px;margin-bottom:4px\">"+text+"</div>":text;
        } else if(m.capturedStart(4)>=0) {
            auto data=icons.value(m.captured(5));
            if(data.isEmpty()) out+=":"+m.captured(4)+":";
            else {
                const QString size=compact?"16":"21";
                out+="<img width=\""+size+"\" height=\""+size+"\" src=\"data:image/png;base64,"+data+"\" alt=\":"+m.captured(4)+":\" />";
            }
        } else if(m.capturedStart(6)>=0) {
            const auto marker=m.captured(6);
            auto body=formatSpan(m.captured(7),icons,compact,depth+1);
            if(marker=="***") out+="<b><i>"+body+"</i></b>";
            else {
                QString tag=marker=="**"?"b":marker=="__"?"u":marker=="~~"?"s":"i";
                out+="<"+tag+">"+body+"</"+tag+">";
            }
        } else if(m.capturedStart(8)>=0) {
            out+="<span style=\"color:#aebbd1\">▏ "+formatSpan(m.captured(8),icons,compact,depth+1)+"</span>";
        } else if(m.capturedStart(9)>=0) out+=escaped(m.captured(9));
        else out+="<a style=\"color:#79c6ff\" href=\""+m.captured().toHtmlEscaped()+"\">"+escaped(m.captured())+"</a>";
    }
    return out+escaped(s.mid(pos));
}
QString renderMarkup(QString input,const QHash<QString,QString> &icons,bool compact) {
    return formatSpan(input,icons,compact,0);
}
// Search and display must agree about pipes inside inline and fenced code.
static QStringList splitSpoilers(const QString &content) {
    if(!content.contains("||")) return {content};
    QStringList parts;
    static const QRegularExpression spoiler(R"re(```[\s\S]*?```|`[^`\n]*`|\|\|([\s\S]+?)\|\|)re");
    auto matches=spoiler.globalMatch(content);
    int pos=0;
    while(matches.hasNext()) {
        auto m=matches.next();
        if(m.capturedStart(1)<0) continue;
        parts<<content.mid(pos,m.capturedStart()-pos)<<m.captured(1);
        pos=m.capturedEnd();
    }
    parts<<content.mid(pos);
    return parts;
}
QString searchableText(const QString &content) {
    if(!content.contains("||")) return content;
    auto parts=splitSpoilers(content);
    for(int i=1;i<parts.size();i+=2) parts[i]="[SPOILER]";
    return parts.join(QString());
}
MessageText::MessageText(QString content,bool quote,Media *images,QSet<int> expanded):
    parts(splitSpoilers(content)),opened(std::move(expanded)),media(images),compact(quote) {
    setWordWrap(!quote);
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::LinksAccessibleByMouse|Qt::LinksAccessibleByKeyboard);
    connect(this,&QLabel::linkActivated,this,[this](QString url){
        if(!url.startsWith("spoiler:")) {safeLink(url);return;}
        int i=url.mid(8).toInt();
        if(i>0 && i<parts.size() && i%2 && !opened.contains(i)) {
            opened.insert(i);draw();
            if(revealed) revealed(parts[i]);
        }
    });
    draw();
}
void MessageText::mouseReleaseEvent(QMouseEvent *e) {
    bool link=cursor().shape()==Qt::PointingHandCursor;
    auto old=opened;
    QLabel::mouseReleaseEvent(e);
    if(jump && !link && old==opened && !hasSelectedText() && e->button()==Qt::LeftButton) jump();
}
bool MessageText::hides(QString url) const {
    for(int i=1;i<parts.size();i+=2) if(!opened.contains(i) && parts[i].contains(url)) return true;
    return false;
}
void MessageText::resetSimple(QString content) {
    parts.clear();parts.append(std::move(content));
    opened.clear();icons.clear();requested.clear();
    if(parts.first().isEmpty()) {clear();return;}
    draw();
}
void MessageText::draw() {
    static const QRegularExpression special(R"re([<*>_~`]|https://|\S{25})re");
    if(parts.size()==1 && !parts.first().isEmpty() && !parts.first().contains(special)) {
        setTextFormat(Qt::PlainText);
        setText(parts.first());
        return;
    }
    setTextFormat(Qt::RichText);
    QString html,visible;
    for(int i=0;i<parts.size();++i) {
        if(i%2 && !opened.contains(i)) {html+=spoilerLink(i);continue;}
        html+=renderMarkup(parts[i],icons,compact);visible+=parts[i]+"\n";
    }
    setText(html.isEmpty()?"<i>Message content unavailable</i>":html);
    if(!media || media->economy || media->conserving) return;
    static const QRegularExpression pattern(R"re(```[\s\S]*?```|`[^`\n]*`|<a?:[A-Za-z0-9_]{1,32}:([0-9]{1,20})>)re");
    auto matches=pattern.globalMatch(visible);
    while(matches.hasNext() && requested.size()<16) {
        auto mid=matches.next().captured(1);
        if(!validId(mid) || requested.contains(mid)) continue;
        requested.insert(mid);
        media->emoji(mid,[self=QPointer<MessageText>(this),mid](QString data){
            if(!self || data.isEmpty()) return;
            self->icons[mid]=data;self->draw();
        });
    }
}
