#pragma once

#include <string>
#include <vector>

namespace demo {
struct Frame {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba;
};

// 主线程按需请求固定姿态。0 最终色，1 基础色，2 法线深度，3 卡通色，4 内轮廓。
Frame render(std::string scene, std::string path, bool outline, int frame, int view);
std::string gpu();
int frameCount(std::string scene);
bool hasPrivate();
void offline(bool enable);
bool offline();
}
