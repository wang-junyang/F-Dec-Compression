/* F-Dec board integration for NORENV; see THIRD_PARTY.md. */
#include "w25qxx.h"
#include "spi.h"
#include <string.h>

extern u32 w25_total_read;
extern SPI_HandleTypeDef SPI2_Handler;

static HAL_StatusTypeDef SPI2_Transfer(u8 *tx, u8 *rx, u16 size)
{
    return HAL_SPI_TransmitReceive(&SPI2_Handler, tx, rx, size, 1000);
}

int W25QXX_Read_Burst(u8 *dst, u32 address, u16 length)
{
    /* HAL can load or store several bytes at once. Keep the transfer buffer
     * aligned and use it for both directions, as HAL_SPI_Receive does. */
    union {
        uint32_t align;
        u8 bytes[5 + 64];
    } frame;
    if (length > sizeof(frame.bytes) - 5)
        return -1;
    if (!length)
        return 0;

    unsigned header = 0;
    frame.bytes[header++] = W25X_ReadData;
    if (W25QXX_TYPE == W25Q256)
        frame.bytes[header++] = (u8) (address >> 24);
    frame.bytes[header++] = (u8) (address >> 16);
    frame.bytes[header++] = (u8) (address >> 8);
    frame.bytes[header++] = (u8) address;
    memset(frame.bytes + header, 0xff, length);

    w25_total_read += length;
    W25QXX_CS(0);
    HAL_StatusTypeDef status = SPI2_Transfer(frame.bytes, frame.bytes, header + length);
    W25QXX_CS(1);
    if (status != HAL_OK)
        return -1;
    memcpy(dst, frame.bytes + header, length);
    return 0;
}
