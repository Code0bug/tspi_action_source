#ifndef MEDIA_SERVICE_GPMF_WRITER_H
#define MEDIA_SERVICE_GPMF_WRITER_H

#include "../imu_manager.h"

#include <cstdint>
#include <vector>

std::vector<uint8_t> makeGpmfPacket(const std::vector<ImuData> &samples,
                                    uint32_t totalSamples);

#endif
