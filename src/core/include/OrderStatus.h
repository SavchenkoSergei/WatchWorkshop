#pragma once
#include <string>

enum class OrderStatus { Accepted = 0, Diagnostics, InProgress, Ready, Issued };

inline std::string statusToString(OrderStatus s) {
    switch (s) {
        using enum OrderStatus;
    case Accepted:    return "Принят";
    case Diagnostics: return "На диагностике";
    case InProgress:  return "В работе";
    case Ready:       return "Готов";
    case Issued:      return "Выдан";
    }
    return "?";
}
