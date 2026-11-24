#pragma once

#if defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
#define SPI_SUPPORT 1
#endif

#include <cstdint>

#include "ZeDMDComm.h"

#if defined(SPI_SUPPORT)
#include <gpiod.h>
#include <linux/spi/spidev.h>

#if (defined(GPIOD_API_VERSION) && (GPIOD_API_VERSION >= 2)) || \
    (defined(GPIOD_VERSION_MAJOR) && (GPIOD_VERSION_MAJOR >= 2))
#define ZEDMD_GPIOD_API_V2 1
#endif

#define GPIO_CHIP "/dev/gpiochip0"
#define SPI_DEVICE "/dev/spidev0.0"
#else
// Forward declarations so non-Linux builds can compile the stub implementation.
struct gpiod_chip;
struct gpiod_line;
#endif

class ZeDMDSpi : public ZeDMDComm
{
 public:
  ZeDMDSpi() : ZeDMDComm()
  {
    SetInstanceName("SPI");
    m_compression = false;
    m_zoneStream = false;
    m_keepAliveNotSupported = true;
  }
  ~ZeDMDSpi() { Disconnect(); }

  bool Connect() override;
  void Disconnect() override;
  bool IsConnected() override;
  using ZeDMDComm::QueueCommand;
  void QueueFrame(uint8_t* buffer, int size) override { QueueFrameWithEffects(buffer, size, ZeDMDLightPacket{}); }
  void QueueCommand(char command, uint8_t* buffer, int size) override;

  void SetSpeed(uint32_t speed) { m_speed = speed; }
  void SetFramePause(uint8_t pause) { m_framePause = pause; }
  void SetWidth(uint16_t width) { m_width = width; }
  void SetHeight(uint16_t height) { m_height = height; }
  // Sends a frame's lines in the order 0, h/2, 1, h/2 + 1, ... and says so in
  // its trailer (ZeDMDLightPacket::FrameLinesInterleaved).
  void SetInterleavedLines(bool interleaved) { m_interleavedLines = interleaved; }

 protected:
  bool SendFrameWithEffects(const uint8_t* data, uint16_t size, const uint8_t* effects) override;
  bool SendChunks(const uint8_t* pData, uint16_t size) override;
  void Reset() override;

 private:
  bool IsSupportedPlatform() const;
  bool Transfer(const uint8_t* data, uint16_t size, const uint8_t* effects);

  uint32_t m_speed = 72000000;  // 72MHz
  uint8_t m_framePause = 0;     // 0ms
  bool m_interleavedLines = false;
  int m_fileDescriptor = -1;
  // A frame and its trailer, contiguous for one SPI transfer.
  std::vector<uint8_t> m_transferBuffer;
#if defined(SPI_SUPPORT)
  gpiod_chip* m_gpioChip = nullptr;
#if defined(ZEDMD_GPIOD_API_V2)
  gpiod_line_request* m_csLine = nullptr;
#else
  gpiod_line* m_csLine = nullptr;
#endif
#endif
  bool m_connected = false;
};
