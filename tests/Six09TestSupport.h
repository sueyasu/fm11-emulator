// SPDX-License-Identifier: MIT
#pragma once
#include "Cpu6x09.h"
#include <stdexcept>
#include <string_view>
inline void setReg(Cpu6x09& cpu,std::string_view name,std::uint32_t value) {
    auto r=cpu.registers();
    if(name=="pc")r.pc=value;
    else if(name=="s")r.s=value;
    else if(name=="u")r.u=value;
    else if(name=="x")r.x=value;
    else if(name=="y")r.y=value;
    else if(name=="v")r.v=value;
    else if(name=="a")r.a=value;
    else if(name=="b")r.b=value;
    else if(name=="e")r.e=value;
    else if(name=="f")r.f=value;
    else if(name=="cc")r.cc=value;
    else if(name=="dp")r.dp=value;
    else if(name=="md")r.md=value;
    else if(name=="d"){r.a=value>>8;r.b=value;}
    else if(name=="w"){r.e=value>>8;r.f=value;}
    else if(name=="q"){r.a=value>>24;r.b=value>>16;r.e=value>>8;r.f=value;}
    else throw std::invalid_argument("unknown test register");
    cpu.setRegisters(r);
}
