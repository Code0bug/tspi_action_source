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

ImuManager::ImuManager(MediaManager &media) : media_(media) {}

ImuManager::~ImuManager()
{
    stop();
}

bool ImuManager::writeSysfs(ImuPathIndex index, const char *value)
{
    const char *path = imu_file_paths[index];
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        perror(path);
        return false;
    }

    size_t len = strlen(value);
    ssize_t written = write(fd, value, len);
    close(fd);

    if (written != static_cast<ssize_t>(len)) {
        fprintf(stderr, "Failed to write %s\n", path);
        return false;
    }
    return true;
}

bool ImuManager::enableIioBuffer()
{
    if (!writeSysfs(CURRENT_TIMESTAMP_CLOCK, "monotonic"))
        return false;

    for (int i = IN_ACCEL_X_EN; i <= BUFFER_ENABLE; ++i) {
        if (!writeSysfs(static_cast<ImuPathIndex>(i), "1"))
            return false;
    }

    return true;
}

void ImuManager::start()
{
    fd_ = open("/dev/" IIO_DEVICE_NAME, O_RDONLY);
    if (fd_ < 0)
        perror("/dev/" IIO_DEVICE_NAME);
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
    if (!enableIioBuffer())
        return;

    recording_ = true;
    thread_ = std::thread(&ImuManager::run, this);
}

void ImuManager::stopRecord()
{
    if (!thread_.joinable())
        return;

    recording_ = false;
    thread_.join();
    if (!writeSysfs(BUFFER_ENABLE, "0"))
        fprintf(stderr, "Failed to disable IIO buffer\n");
}

int16_t ImuManager::readAxis(const unsigned char *data)
{
    uint16_t value = (static_cast<uint16_t>(data[0]) << 8) | data[1];
    return value < 0x8000 ? static_cast<int16_t>(value)
                          : static_cast<int16_t>(static_cast<int32_t>(value) - 65536);
}

void ImuManager::run()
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

        // 六轴按大端存储，时间戳按本机字节序存储并对齐到 8 字节
        memcpy(&data.timestamp_us, scan + TIMESTAMP_OFFSET, sizeof(data.timestamp_us));
        data.timestamp_us /= 1000;
        data.ax = readAxis(scan);
        data.ay = readAxis(scan + 2);
        data.az = readAxis(scan + 4);
        data.gx = readAxis(scan + 6);
        data.gy = readAxis(scan + 8);
        data.gz = readAxis(scan + 10);

        /**
         * Imu 更新速率较大（如 4kHz），不适合逐帧写入
         * 这里积攒 100ms 的数据缓冲作为一个 Batch，再写入 Mp4
         */
        if (!samples.empty() && data.timestamp_us >= samples.front().timestamp_us &&
            data.timestamp_us - samples.front().timestamp_us >= 100000) {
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
