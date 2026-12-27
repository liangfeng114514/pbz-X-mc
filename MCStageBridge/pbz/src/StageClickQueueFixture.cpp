#include "StageClickQueue.hpp"
using C=stage::live::ClickQueue;
namespace {
constexpr bool clicks(){
    C q;
    q.press(C::Raw,100);q.press(C::Legacy,106);
    if(q.sample(true,false,false,114)!=0||q.sample(true,true,false,120)!=1)return false;
    q.press(C::Raw,150);q.press(C::Raw,175);
    if(q.sample(true,true,false,178)!=2)return false;
    q.press(C::Legacy,205);
    if(q.sample(false,false,true,206)||q.sample(true,true,true,215))return false;
    if(q.sample(true,true,true,280)||q.sample(true,true,false,290))return false; // do not replay a held click
    q.press(C::Raw,291);
    if(q.sample(true,true,true,302)!=1||q.sample(true,true,true,366))return false;
    q.sample(true,true,false,380);q.sample(true,true,true,420);
    if(q.sample(true,true,true,445)||q.sample(true,true,true,458)!=1)return false;
    q.press(C::Raw,474);
    if(q.sample(true,true,true,475))return false; // late copy of the same press
    q.press(C::Raw,700);
    return q.sample(true,true,false,901)==0&&q.forwarded==5;
}
static_assert(clicks());
}
