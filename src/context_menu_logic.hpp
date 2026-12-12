#pragma once
#include <cstdint>
#include <cmath>
namespace ContextMenuLogic {
enum class Event {None,Open,Tap,Confirm,Cancel};
constexpr std::uint32_t HoldMs=260;
struct Input {bool enabled=false,down=false,cancel=false;float stick=0;std::uint32_t tick=0;};
struct GripSample {unsigned valid=0,down=0,blocked=0;float scroll=0;unsigned restrained=0;};
// Input edges are sampled on the worker, consumed on the game UI thread.
// A held button across focus/loading cannot open or confirm another menu.
struct State {
    bool armed=false,held=false,open=false,expanded=false,quick=false;unsigned selected=0,count=0;
    std::uint32_t pressedAt=0;
    bool Visible()const{return open&&expanded;}
    bool QuickSelected()const{return Visible()&&quick&&selected==0;}
    unsigned EntryCount()const{return count+unsigned(quick);}
    int direction=0;std::uint32_t repeat=0,delay=0;
    Event Tick(const Input& in){
        if(!in.enabled){const bool was=open;*this={};return was?Event::Cancel:Event::None;}
        // Movement cancels even on the frame which releases the menu button. Otherwise
        // walking away and releasing together dispatches the frozen action.
        if(in.cancel){const bool was=open;open=false;held=in.down;armed=false;
            return was?Event::Cancel:Event::None;}
        if(!in.down){armed=true;if(held){held=false;if(open){open=false;return expanded?Event::Confirm:Event::Tap;}}}
        if(in.down&&!held&&armed){held=true;armed=false;pressedAt=in.tick;return Event::Open;}
        if(open&&held&&in.tick-pressedAt>=HoldMs)expanded=true;
        if(Visible()&&count&&std::isfinite(in.stick)){
            const int next=in.stick>.60f?-1:in.stick<-.60f?1:0;
            if(!next){direction=0;repeat=0;}
            else if(next!=direction||in.tick-repeat>=delay){
                if(quick){
                    if(next<0&&selected) --selected;
                    if(next>0) selected=selected+1<EntryCount()?selected+1:1;
                }else selected=(selected+count+next)%count;
                repeat=in.tick;delay=next!=direction?350:180;direction=next;
            }
        }
        return Event::None;
    }
    void Begin(unsigned size,bool quickRow=false){
        count=size;quick=quickRow;selected=unsigned(quick);direction=0;repeat=0;open=size!=0;expanded=false;
    }
    void BeginQuick(){Begin(0,true);selected=0;open=expanded=true;}
    // The parent release only opens this list. Confirming one of its rows
    // requires a new press and release; another idle UI tick cannot select it.
    void BeginSubmenu(unsigned size){Begin(size);expanded=true;held=false;armed=true;}
};
}
