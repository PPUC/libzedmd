#include "ZeDMDSpi.h"

#if defined(SPI_SUPPORT)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
constexpr uint8_t kSpiBitsPerWord = 8;
constexpr uint8_t kSpiMode = SPI_MODE_0;
constexpr unsigned int kCsGpio = 25;  // GPIO25 on Raspberry Pi
constexpr const char kGpioConsumer[] = "ZeDMDSpi";
constexpr const char kSpiBufSizePath[] = "/sys/module/spidev/parameters/bufsiz";

uint32_t GetSpiKernelBufSize()
{
  static uint32_t cachedBufSize = 0;
  if (cachedBufSize != 0)
  {
    return cachedBufSize;
  }

  std::ifstream bufFile(kSpiBufSizePath);
  uint32_t parsed = 0;
  if (bufFile.is_open() && (bufFile >> parsed) && parsed > 0)
  {
    cachedBufSize = parsed;
    return cachedBufSize;
  }

  cachedBufSize = 4096;  // fallback if sysfs entry is unavailable
  return cachedBufSize;
}
}  // namespace

bool ZeDMDSpi::IsSupportedPlatform() const
{
  std::ifstream model("/proc/device-tree/model");
  if (!model.is_open())
  {
    return false;
  }
  std::string line;
  std::getline(model, line);
  return line.find("Raspberry Pi") != std::string::npos;
}

bool ZeDMDSpi::Connect()
{
  if (!IsSupportedPlatform())
  {
    Log("ZeDMDSpi: unsupported platform. This transport only runs on Raspberry Pi with Linux.");
    return false;
  }

  // A frame and its trailer go in one transfer, which spidev limits to its buffer size.
  if (GetSpiKernelBufSize() < uint32_t(m_width) * m_height * 2 + ZeDMDLightPacket::Size)
  {
    Log("ZeDMDSpi: frame plus effect trailer exceed spidev.bufsiz, set spidev.bufsiz=65536; refusing to start");
    return false;
  }
  if (m_connected)
  {
    return true;
  }

  m_fileDescriptor = open(SPI_DEVICE, O_RDWR | O_CLOEXEC);
  if (m_fileDescriptor < 0)
  {
    Log("ZeDMDSpi: couldn't open SPI device %s: %s", SPI_DEVICE, strerror(errno));
    return false;
  }
  Log("ZeDMDSpi: opened SPI device %s", SPI_DEVICE);

  if (ioctl(m_fileDescriptor, SPI_IOC_WR_MODE, &kSpiMode) < 0)
  {
    Log("ZeDMDSpi: couldn't set SPI mode: %s", strerror(errno));
    Disconnect();
    return false;
  }
  uint8_t bitsPerWord = kSpiBitsPerWord;
  if (ioctl(m_fileDescriptor, SPI_IOC_WR_BITS_PER_WORD, &bitsPerWord) < 0)
  {
    Log("ZeDMDSpi: couldn't set SPI bits/word: %s", strerror(errno));
    Disconnect();
    return false;
  }

  if (ioctl(m_fileDescriptor, SPI_IOC_WR_MAX_SPEED_HZ, &m_speed) < 0)
  {
    Log("ZeDMDSpi: couldn't set SPI speed: %s", strerror(errno));
    Disconnect();
    return false;
  }
  Log("ZeDMDSpi: set SPI speed %d", m_speed);

  m_gpioChip = gpiod_chip_open(GPIO_CHIP);
  if (!m_gpioChip)
  {
    Log("ZeDMDSpi: couldn't open gpio chip %s: %s", GPIO_CHIP, strerror(errno));
    Disconnect();
    return false;
  }

#if defined(ZEDMD_GPIOD_API_V2)
  gpiod_line_settings* lineSettings = gpiod_line_settings_new();
  if (!lineSettings)
  {
    Log("ZeDMDSpi: couldn't allocate GPIO line settings: %s", strerror(errno));
    Disconnect();
    return false;
  }
  gpiod_line_settings_set_direction(lineSettings, GPIOD_LINE_DIRECTION_OUTPUT);
  gpiod_line_settings_set_output_value(lineSettings, GPIOD_LINE_VALUE_ACTIVE);

  gpiod_line_config* lineConfig = gpiod_line_config_new();
  if (!lineConfig)
  {
    Log("ZeDMDSpi: couldn't allocate GPIO line config: %s", strerror(errno));
    gpiod_line_settings_free(lineSettings);
    Disconnect();
    return false;
  }
  if (gpiod_line_config_add_line_settings(lineConfig, &kCsGpio, 1, lineSettings) < 0)
  {
    Log("ZeDMDSpi: couldn't configure CS gpio %d: %s", kCsGpio, strerror(errno));
    gpiod_line_config_free(lineConfig);
    gpiod_line_settings_free(lineSettings);
    Disconnect();
    return false;
  }

  gpiod_request_config* requestConfig = gpiod_request_config_new();
  if (!requestConfig)
  {
    Log("ZeDMDSpi: couldn't allocate GPIO request config: %s", strerror(errno));
    gpiod_line_config_free(lineConfig);
    gpiod_line_settings_free(lineSettings);
    Disconnect();
    return false;
  }
  gpiod_request_config_set_consumer(requestConfig, kGpioConsumer);

  m_csLine = gpiod_chip_request_lines(m_gpioChip, requestConfig, lineConfig);
  gpiod_request_config_free(requestConfig);
  gpiod_line_config_free(lineConfig);
  gpiod_line_settings_free(lineSettings);
  if (!m_csLine)
  {
    Log("ZeDMDSpi: couldn't request CS gpio %d: %s", kCsGpio, strerror(errno));
    Disconnect();
    return false;
  }

  // Create a rising edge to switch ZeDMD from loopback to SPI mode.
  // Keep CS high when idle.
  gpiod_line_request_set_value(m_csLine, kCsGpio, GPIOD_LINE_VALUE_INACTIVE);
  std::this_thread::sleep_for(std::chrono::microseconds(100));
  gpiod_line_request_set_value(m_csLine, kCsGpio, GPIOD_LINE_VALUE_ACTIVE);
#else
  m_csLine = gpiod_chip_get_line(m_gpioChip, kCsGpio);
  if (!m_csLine)
  {
    Log("ZeDMDSpi: couldn't get CS gpio %d: %s", kCsGpio, strerror(errno));
    Disconnect();
    return false;
  }

  if (gpiod_line_request_output(m_csLine, kGpioConsumer, 1) < 0)
  {
    Log("ZeDMDSpi: couldn't request CS gpio %d as output: %s", kCsGpio, strerror(errno));
    Disconnect();
    return false;
  }

  // Create a rising edge to switch ZeDMD from loopback to SPI mode.
  // Keep CS high when idle.
  gpiod_line_set_value(m_csLine, 0);
  std::this_thread::sleep_for(std::chrono::microseconds(100));
  gpiod_line_set_value(m_csLine, 1);
#endif

  Log("ZeDMDSpi: signaling via GPIO %d established", kCsGpio);

  m_connected = true;
  return true;
}

void ZeDMDSpi::Disconnect()
{
  if (m_csLine)
  {
#if defined(ZEDMD_GPIOD_API_V2)
    gpiod_line_request_set_value(m_csLine, kCsGpio, GPIOD_LINE_VALUE_ACTIVE);
    gpiod_line_request_release(m_csLine);
#else
    gpiod_line_set_value(m_csLine, 1);
    gpiod_line_release(m_csLine);
#endif
    m_csLine = nullptr;
  }
  if (m_gpioChip)
  {
    gpiod_chip_close(m_gpioChip);
    m_gpioChip = nullptr;
  }
  if (m_fileDescriptor >= 0)
  {
    close(m_fileDescriptor);
    m_fileDescriptor = -1;
  }
  m_connected = false;
}

bool ZeDMDSpi::IsConnected() { return m_connected; }

void ZeDMDSpi::Reset() {}

void ZeDMDSpi::QueueCommand(char command, uint8_t* buffer, int size)
{
  switch (command)
  {
    case ZEDMD_COMM_COMMAND::ClearScreen:
      // Queue a black frame instead of sending it directly, to not interleave with the run thread's transfer. It
      // replaces a waiting frame and keeps that frame's light changes.
      QueueFrame((uint8_t*)m_allBlack, GetWidth() * GetHeight() * 2);  // RGB565
      break;

    default:
      // ZeDMDComm::QueueCommand(command, buffer, size);
      // Drop commands other than ClearScreen for SPI transport for now.
      break;
  }
}

bool ZeDMDSpi::SendChunks(const uint8_t* data, uint16_t size)
{
  // The receiver expects a trailer after every frame, so a frame without light changes gets an empty one.
  ZeDMDLightPacket empty;
  empty.Seal();
  return Transfer(data, size, empty.bytes);
}

bool ZeDMDSpi::SendFrameWithEffects(const uint8_t* data, uint16_t size, const uint8_t* effects)
{
  return Transfer(data, size, effects);
}

bool ZeDMDSpi::Transfer(const uint8_t* data, uint16_t size, const uint8_t* effects)
{
  if (!m_connected || m_fileDescriptor < 0) return false;

  // Frame and trailer in one transfer, without a gap: the receiver's DMA moves from the frame buffer to the trailer
  // buffer by itself (chained channels), so nothing on either side has to react in between.
  const uint32_t total = uint32_t(size) + ZeDMDLightPacket::Size;
  if (total > GetSpiKernelBufSize())
  {
    Log("ZeDMDSpi: frame and trailer (%u bytes) exceed spidev.bufsiz", total);
    return false;
  }
  m_transferBuffer.resize(total);
  const uint32_t lineBytes = uint32_t(m_width) * 2;
  if (m_interleavedLines && m_height % 2 == 0 && size == lineBytes * m_height)
  {
    // Lines r and r + h/2, which a panel scans together, one after the other: the receiver can show a scan row as
    // soon as both have arrived.
    const uint16_t half = m_height / 2;
    for (uint16_t line = 0; line < m_height; ++line)
    {
      const uint16_t y = line / 2 + (line % 2) * half;
      memcpy(m_transferBuffer.data() + line * lineBytes, data + y * lineBytes, lineBytes);
    }
    ZeDMDLightPacket trailer;
    memcpy(trailer.bytes, effects, ZeDMDLightPacket::Size);
    trailer.bytes[ZeDMDLightPacket::FrameFlags] |= ZeDMDLightPacket::FrameLinesInterleaved;
    trailer.Seal();
    memcpy(m_transferBuffer.data() + size, trailer.bytes, ZeDMDLightPacket::Size);
  }
  else
  {
    memcpy(m_transferBuffer.data(), data, size);
    memcpy(m_transferBuffer.data() + size, effects, ZeDMDLightPacket::Size);
  }

  spi_ioc_transfer transfer{};
  transfer.tx_buf = reinterpret_cast<__u64>(m_transferBuffer.data());
  transfer.len = total;
  transfer.speed_hz = m_speed;
  transfer.bits_per_word = kSpiBitsPerWord;

  const int result = ioctl(m_fileDescriptor, SPI_IOC_MESSAGE(1), &transfer);
  if (result != (int)total)
  {
    Log("ZeDMDSpi: incomplete frame/effects transfer: %d/%u (%s)", result, total, strerror(errno));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return false;
  }
  // The receiver restarts its state machine and re-arms DMA after each trailer.
  if (m_framePause) std::this_thread::sleep_for(std::chrono::milliseconds(m_framePause));
  else std::this_thread::sleep_for(std::chrono::microseconds(100));
  return true;
}

#else  // non-Linux or non-aarch64 stub

bool ZeDMDSpi::IsSupportedPlatform() const { return false; }

bool ZeDMDSpi::Connect()
{
  Log("ZeDMDSpi: unsupported platform. SPI only runs on Raspberry Pi with Linux.");
  return false;
}

void ZeDMDSpi::Disconnect() {}

bool ZeDMDSpi::IsConnected() { return false; }

void ZeDMDSpi::Reset() {}

void ZeDMDSpi::QueueCommand(char command, uint8_t* buffer, int size) { ZeDMDComm::QueueCommand(command, buffer, size); }

bool ZeDMDSpi::SendChunks(const uint8_t*, uint16_t) { return false; }
bool ZeDMDSpi::SendFrameWithEffects(const uint8_t*, uint16_t, const uint8_t*) { return false; }

#endif  // __linux__
