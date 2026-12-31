#include "editor.h"

namespace fc {
using P=EditPart;
EditPart Timeline::hit(float px,float py)const {
    if(Box{15,11,79,36}.hit(px,py))return P::Back;
    if(Box{671,11,32,35}.hit(px,py))return P::Minimize;
    if(Box{706,11,32,35}.hit(px,py))return P::Close;
    if(video.hit(px,py))return P::Video;
    if(Box{400,470,35,36}.hit(px,py))return P::Next;
    if(Box{317,470,35,36}.hit(px,py))return P::Previous;
    if(Box{356,466,40,43}.hit(px,py))return P::Play;
    if(Box{606,585,130,40}.hit(px,py))return P::Save;
    if(py>=strip.y-8&&py<strip.y+strip.h+8&&px>=14&&px<738) {
        float start=x(range.first),end=x(range.end);
        if(px<=(start+end)/2&&px>=start-20&&px<=start+5)return P::In;
        if(px>=(start+end)/2&&px>=end-5&&px<=end+20)return P::Out;
        return P::Seek;
    }
    return P::None;
}
void Timeline::set(EditPart part,int index) {
    if(part==P::In) {
        range.first=std::clamp(index,0,range.end-1);
        pos=range.first;
    } else if(part==P::Out) {
        range.end=std::clamp(index,range.first+1,frames);
        pos=range.end;
    } else pos=std::clamp(index,range.first,range.end);
}
void Timeline::begin(EditPart part,float px) {
    selected=drag=part;
    if(part==P::In||part==P::Out) {
        int index=part==P::In?range.first:range.end;
        offset=px-x(index);
        set(part,index);
    } else {offset=0;move(px);}
}
void Timeline::move(float px) {
    if(drag==P::None)return;
    auto ratio=std::clamp((double(px)-offset-strip.x)/strip.w,0.,1.);
    set(drag,int(std::llround(ratio*frames)));
}
void Timeline::step(int count) {
    const int index=selected==P::In?range.first:selected==P::Out?range.end:shownFrame();
    set(selected,index+count);
}
}
