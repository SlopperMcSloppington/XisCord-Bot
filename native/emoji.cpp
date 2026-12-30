// SPDX-License-Identifier: GPL-3.0-only
#include "backend.hpp"
#include <array>

namespace xc {
namespace {
using Text=std::u32string_view;
struct Emoji { Text symbol, name; };
constexpr Emoji names[]={
#include "emoji_names.inc"
};
// Index the sorted table in 64-codepoint blocks (about 4 KiB, read-only).
// Most glyphs have one possible match and need no prefix string or allocation.
constexpr auto blocks=[]{
    std::array<std::uint16_t,0x1fb00/64+1> index{};
    size_t next=0;
    for(size_t block=0;block<index.size();++block) {
        while(next<std::size(names) && names[next].symbol.front()<block*64)++next;
        index[block]=static_cast<std::uint16_t>(next);
    }
    return index;
}();
static_assert(blocks.back()==std::size(names),"Expand the Unicode lookup range");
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
    std::u32string out;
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
            auto first=names+blocks[c/64],last=names+blocks[c/64+1];
            // Only longer entries with the same prefix remain after each step.
            for(size_t i=0,depth=0;i<text.size() && first!=last;++i,++depth) {
                const auto ch=text[i];
                first=std::lower_bound(first,last,ch,[depth](const Emoji &e,char32_t value){
                    return e.symbol[depth]<value;
                });
                if(first==last || first->symbol[depth]!=ch)break;
                if(first+1==last || first[1].symbol[depth]!=ch)last=first+1;
                else last=std::upper_bound(first+1,last,ch,[depth](char32_t value,const Emoji &e){
                    return value<e.symbol[depth];
                });
                if(i+1<text.size() && text[i+1]==0xfe0e)break;
                const bool emojiStyle=i+1<text.size() && text[i+1]==0xfe0f;
                if(emojiStyle)++i;
                if(i+1<text.size() && tone(text[i+1]))++i;
                if(first->symbol.size()==depth+1) {
                    if(!emojiStyle && depth==0 && (c==U'©'||c==U'®'||c==U'™'))break;
                    used=i+1;
                    name=first->name;
                    ++first;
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
