#ifndef MEDIA_SERVICE_IMU_MANAGER_H
#define MEDIA_SERVICE_IMU_MANAGER_H

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

class MediaManager;

struct ImuData {
    int16_t ax, ay, az;
    int16_t gx, gy, gz;
    int64_t timestamp_ns;
};

class ImuManager {
public:
    explicit ImuManager(MediaManager &media);
    ~ImuManager();

    ImuManager(const ImuManager &) = delete;
    ImuManager &operator=(const ImuManager &) = delete;

    void start();
    void stop();
    void startRecord(const std::string &path);
    void stopRecord();

private:
    void readSamples();
    int16_t readAxis(const unsigned char *data);

    MediaManager &media_;
    int fd_ = -1;
    std::atomic<bool> recording_{false};
    std::thread record_thread_;
};

#endif
