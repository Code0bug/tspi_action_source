#ifndef MEDIA_SERVICE_IMU_MANAGER_H
#define MEDIA_SERVICE_IMU_MANAGER_H

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

#define IIO_DEVICE_NAME  "iio:device0"
#define TIMESTAMP_OFFSET 16
#define SCAN_SIZE        (TIMESTAMP_OFFSET + sizeof(int64_t))

static const char *const imu_file_paths[] = {
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/current_timestamp_clock",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_accel_x_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_accel_y_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_accel_z_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_anglvel_x_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_anglvel_y_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_anglvel_z_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/scan_elements/in_timestamp_en",
    "/sys/bus/iio/devices/" IIO_DEVICE_NAME "/buffer/enable",
};

class MediaManager;

struct ImuData {
    int16_t ax, ay, az;
    int16_t gx, gy, gz;
    uint64_t timestamp_us;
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
    enum ImuPathIndex {
        CURRENT_TIMESTAMP_CLOCK = 0,
        IN_ACCEL_X_EN,
        IN_ACCEL_Y_EN,
        IN_ACCEL_Z_EN,
        IN_ANGLVEL_X_EN,
        IN_ANGLVEL_Y_EN,
        IN_ANGLVEL_Z_EN,
        IN_TIMESTAMP_EN,
        BUFFER_ENABLE,
    };

    bool writeSysfs(ImuPathIndex index, const char *value);
    bool enableIioBuffer();
    void run();
    int16_t readAxis(const unsigned char *data);

    MediaManager &media_;
    int fd_ = -1;
    std::atomic<bool> recording_{false};
    std::thread thread_;
};

#endif
