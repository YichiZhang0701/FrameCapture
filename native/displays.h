#pragma once
#include "base.h"

namespace fc {
struct Display {
    HMONITOR handle{};
    Bounds bounds{};
    wstring device,key,name;
    int number{};
    bool primary{};
    wstring label() const {return L"显示器 "+std::to_wstring(number);}
};
using Displays=std::vector<Display>;
Displays connectedDisplays();
// Only a first launch may default to the primary display. A missing saved ID
// must never silently select whatever now happens to have its old GDI name.
int findDisplay(const Displays&,const wstring& key,const wstring& legacy={});
}
