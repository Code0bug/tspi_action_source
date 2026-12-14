#include "gpmf_writer.h"

#include <cstring>

namespace {
using Bytes = std::vector<uint8_t>;

void appendInteger(Bytes &data, uint64_t value, int size)
{
    for (int i = size - 1; i >= 0; --i)
        data.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

void appendKlv(Bytes &output, const char *key, char type, uint8_t size,
               uint16_t repeat, const Bytes &value)
{
    output.insert(output.end(), key, key + 4);
    output.push_back(static_cast<uint8_t>(type));
    output.push_back(size);
    appendInteger(output, repeat, 2);
    output.insert(output.end(), value.begin(), value.end());
    while (output.size() % 4)
        output.push_back(0);
}

void appendString(Bytes &output, const char *key, const char *value, size_t length)
{
    appendKlv(output, key, 'c', static_cast<uint8_t>(length), 1,
              Bytes(value, value + length));
}

void appendNumber(Bytes &output, const char *key, char type, uint64_t value, int size)
{
    Bytes bytes;
    appendInteger(bytes, value, size);
    appendKlv(output, key, type, size, 1, bytes);
}

void appendScale(Bytes &output, float scale)
{
    uint32_t bits;
    std::memcpy(&bits, &scale, sizeof(bits));
    appendNumber(output, "SCAL", 'f', bits, 4);
}

void appendSensor(Bytes &device, const std::vector<ImuData> &samples,
                  uint32_t totalSamples, bool gyro)
{
    Bytes stream;
    const char *name = gyro ? "Gyroscope" : "Accelerometer";
    appendString(stream, "STNM", name, std::strlen(name));
    appendNumber(stream, "TSMP", 'L', totalSamples, 4);
    appendNumber(stream, "STMP", 'J', samples.front().timestamp_us, 8);

    // IMU 朝向
    appendString(stream, "ORIN", "yxz", 3);
    appendString(stream, "ORIO", "XYZ", 3);

    // 按配套驱动的 ±4 g 和 ±1000 °/s 配置换算。
    if (gyro) {
        appendString(stream, "SIUN", "rad/s", 5);
        appendScale(stream, 32768.0f * 180.0f / (1000.0f * 3.14159265358979323846f));
    } else {
        const char unit[] = {'m', '/', 's', static_cast<char>(0xb2)};
        appendString(stream, "SIUN", unit, sizeof(unit));
        appendScale(stream, 32768.0f / (4.0f * 9.80665f));
    }

    Bytes values;
    values.reserve(samples.size() * 6);
    for (const ImuData &sample : samples) {
        appendInteger(values, static_cast<uint16_t>(gyro ? sample.gx : sample.ax), 2);
        appendInteger(values, static_cast<uint16_t>(gyro ? sample.gy : sample.ay), 2);
        appendInteger(values, static_cast<uint16_t>(gyro ? sample.gz : sample.az), 2);
    }
    appendKlv(stream, gyro ? "GYRO" : "ACCL", 's', 6,
              static_cast<uint16_t>(samples.size()), values);
    appendKlv(device, "STRM", 0, 1, static_cast<uint16_t>(stream.size()), stream);
}
}

std::vector<uint8_t> makeGpmfPacket(const std::vector<ImuData> &samples,
                                    uint32_t totalSamples)
{
    Bytes device;
    appendNumber(device, "DVID", 'L', 1, 4);
    appendString(device, "DVNM", "TSPI", 4);
    appendSensor(device, samples, totalSamples, true);
    appendSensor(device, samples, totalSamples, false);

    Bytes packet;
    appendKlv(packet, "DEVC", 0, 1, static_cast<uint16_t>(device.size()), device);
    return packet;
}
