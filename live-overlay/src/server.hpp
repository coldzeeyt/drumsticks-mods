#pragma once
#include <string>

// Tiny local web server for the OBS browser source. Listens on 127.0.0.1 only.
namespace overlay {
    bool start(int port, std::string page);
    void setState(std::string json);
}
