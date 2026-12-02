#include "Main8088Board.h"
#include <stdexcept>

Main8088Board::Main8088Board(CpuType variant):core_(bus_,variant)
{
    if(variant!=CpuType::I8088 && variant!=CpuType::NECV20)
        throw std::invalid_argument("8088 board requires 8088 or V20");
}
std::string_view Main8088Board::name() const {return "FM-11 8088 CPU card";}
CpuCore& Main8088Board::cpu(){return core_;}
const CpuCore& Main8088Board::cpu() const{return core_;}
void Main8088Board::reset(){bus_.reset();core_.reset();}
