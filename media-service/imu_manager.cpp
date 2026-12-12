#include "imu_manager.h"
#include "media_manager.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define IIO_DEVICE_NAME  "iio:device0"
#define IIO_DEV_PATH     "/dev/" IIO_DEVICE_NAME
#define IIO_SYSFS_DIR    "/sys/bus/iio/devices/" IIO_DEVICE_NAME
#define TIMESTAMP_OFFSET 16
#define SCAN_SIZE        (TIMESTAMP_OFFSET + sizeof(int64_t))

static int enable_iio_buffer()
{
    return system("d=" IIO_SYSFS_DIR "\n"
                  "echo monotonic > \"$d/current_timestamp_clock\" || exit 1\n"
                  "for ch in in_accel_x in_accel_y in_accel_z "
                  "in_anglvel_x in_anglvel_y in_anglvel_z in_timestamp; do\n"
                  "    echo 1 > \"$d/scan_elements/${ch}_en\" || exit 1\n"
                  "done\n"
                  "echo 1 > \"$d/buffer/enable\"\n");
}

ImuManager::ImuManager(MediaManager &media) : media_(media) {}

ImuManager::~ImuManager()
{
    stop();
}

void ImuManager::start()
{
    fd_ = open(IIO_DEV_PATH, O_RDONLY);
    if (fd_ < 0)
        perror(IIO_DEV_PATH);
}

void ImuManager::stop()
{
    stopRecord();
    close(fd_);
    fd_ = -1;
}

void ImuManager::startRecord(const std::string &path)
{
    (void)path;
    if (record_thread_.joinable())
        return;

    if (enable_iio_buffer() != 0)
        return;

    recording_ = true;
    record_thread_ = std::thread(&ImuManager::readSamples, this);
}

void ImuManager::stopRecord()
{
    if (!record_thread_.joinable())
        return;

    recording_ = false;
    record_thread_.join();
    if (system("echo 0 > " IIO_SYSFS_DIR "/buffer/enable") != 0)
        fprintf(stderr, "Failed to disable IIO buffer\n");
}

int16_t ImuManager::readAxis(const unsigned char *data)
{
    uint16_t value = (static_cast<uint16_t>(data[0]) << 8) | data[1];
    return value < 0x8000 ? static_cast<int16_t>(value)
                          : static_cast<int16_t>(static_cast<int32_t>(value) - 65536);
}

void ImuManager::readSamples()
{
    unsigned char scan[SCAN_SIZE];
    std::vector<ImuData> samples;

    while (recording_) {
        // 等待数据时定期检查停录状态，避免线程一直阻塞在 read
        struct pollfd pfd = {fd_, POLLIN, 0};
        int ready = poll(&pfd, 1, 100);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (ready == 0)
            continue;
        if (!(pfd.revents & POLLIN)) {
            fprintf(stderr, "IIO poll error: 0x%x\n", pfd.revents);
            break;
        }

        ImuData data;
        ssize_t len = read(fd_, scan, sizeof(scan));
        if (len < 0) {
            if (errno == EINTR)
                continue;
            perror("read");
            break;
        }
        if (len == 0)
            break;
        if (len != (ssize_t)sizeof(scan)) {
            fprintf(stderr, "Expected %zu bytes per scan, got %zd\n",
                    sizeof(scan), len);
            break;
        }

        // 六轴按大端存储，时间戳按本机字节序存储并对齐到 8 字节。
        memcpy(&data.timestamp_ns, scan + TIMESTAMP_OFFSET, sizeof(data.timestamp_ns));
        data.ax = readAxis(scan);
        data.ay = readAxis(scan + 2);
        data.az = readAxis(scan + 4);
        data.gx = readAxis(scan + 6);
        data.gy = readAxis(scan + 8);
        data.gz = readAxis(scan + 10);
        if (!samples.empty() && data.timestamp_ns - samples.front().timestamp_ns >= 100000000) {
            MuxJob job = {};
            job.type = MuxJobType::Imu;
            job.imu = std::move(samples);
            media_.mux_queue.push(std::move(job));
            samples.clear();
        }
        samples.push_back(data);
    }
    if (!samples.empty()) {
        MuxJob job = {};
        job.type = MuxJobType::Imu;
        job.imu = std::move(samples);
        media_.mux_queue.push(std::move(job));
    }
}
