// SPDX-License-Identifier: GPL-3.0-only
#include "backend.hpp"

namespace xc {
namespace {
using Text=std::u32string_view;
struct Emoji { Text symbol, name; };
constexpr Emoji names[]={
#include "emoji_names.inc"
};
bool tone(char32_t c) {return c>=0x1f3fb && c<=0x1f3ff;}
void addTone(std::u32string &out,char32_t c) {
    out+=U":skin-tone-";
    out+=char32_t(U'2'+c-0x1f3fb);
    out+=U':';
}
}

// Prefer the longest complete sequence. A partial joiner or unknown glyph
// must never eat the next word. Treat explicit text presentation literally.
std::u32string emoji_labels(Text text) {
    std::u32string out,key;
    out.reserve(text.size());
    while(!text.empty()) {
        const auto c=text.front();
        if(tone(c)) {
            addTone(out,c);
            text.remove_prefix(1);
            continue;
        }
        Text name;
        size_t used=0;
        const bool keycap=(c==U'#'||c==U'*'||(c>=U'0'&&c<=U'9')) &&
            text.size()>1 && (text[1]==0x20e3 || text[1]==0xfe0f);
        if(keycap || (c>=0x2000 && c<=0x32ff) || (c>=0x1f000 && c<=0x1faff) || c==U'©' || c==U'®') {
            key.clear();
            for(size_t i=0;i<text.size();++i) {
                key+=text[i];
                auto it=std::lower_bound(std::begin(names),std::end(names),Text(key),
                    [](const Emoji &e,Text value){return e.symbol<value;});
                if(it==std::end(names) || it->symbol.substr(0,key.size())!=key)break;
                if(i+1<text.size() && text[i+1]==0xfe0e)break;
                const bool emojiStyle=i+1<text.size() && text[i+1]==0xfe0f;
                if(emojiStyle)++i;
                if(i+1<text.size() && tone(text[i+1]))++i;
                if(it->symbol==key) {
                    if(!emojiStyle && key.size()==1 && (c==U'©'||c==U'®'||c==U'™'))break;
                    used=i+1;
                    name=it->name;
                }
            }
        }
        if(!used) {
            out+=c;
            text.remove_prefix(1);
            continue;
        }
        out+=U':';out+=name;out+=U':';
        for(auto ch:text.substr(0,used))if(tone(ch))addTone(out,ch);
        text.remove_prefix(used);
    }
    return out;
}
}
