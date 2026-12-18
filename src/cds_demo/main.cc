#include <compartment.h>
#include <debug.hh>
#ifdef GATEWAY_SONATA_LCD
#    include <platform-pwm.hh>
#    include <platform-spi.hh>
#    include <thread.h>

extern "C"
{
#    include "st7735/lcd_st7735.h"
#    include "core/lucida_console_12pt.h"
}
#endif

namespace
{
    using Debug = ConditionalDebug<true, "Gateway startup">;

#ifdef GATEWAY_SONATA_LCD
    constexpr uint32_t DisplayBackground = 0x1b1d10; // BGR form of #101d1b.
    constexpr uint32_t DisplayMint = 0xcff2a9;       // BGR form of #a9f2cf.
    constexpr uint32_t DisplayText = 0xf2f6ee;       // BGR form of #eef6f2.

    LCD_Interface displayInterface;
    St7735Context displayContext;

    auto *display_spi()
    {
        return MMIO_CAPABILITY(SonataSpi::Lcd, spi_lcd);
    }

    uint32_t display_spi_write(void *, uint8_t *data, size_t length)
    {
        if (length > SonataSpi::StartByteCountMask)
        {
            return 0;
        }
        auto *spi = display_spi();
        spi->blocking_write(data, static_cast<uint16_t>(length));
        spi->wait_idle();
        return static_cast<uint32_t>(length);
    }

    uint32_t display_gpio_write(void *, bool chipSelectHigh, bool dataMode)
    {
        auto *spi = display_spi();
        spi->chip_select_assert(!chipSelectHigh);
        spi->data_command_set(dataMode);
        return 0;
    }

    void display_delay(uint32_t milliseconds)
    {
        thread_millisecond_wait(milliseconds);
    }

    void fill_rectangle(uint32_t x, uint32_t y, uint32_t width,
                        uint32_t height, uint32_t color)
    {
        (void)lcd_st7735_fill_rectangle(
          &displayContext,
          {{x, y}, width, height},
          color);
    }

    void outline_rectangle(uint32_t x, uint32_t y, uint32_t width,
                           uint32_t height, uint32_t thickness,
                           uint32_t color)
    {
        fill_rectangle(x, y, width, thickness, color);
        fill_rectangle(x, y + height - thickness, width, thickness, color);
        fill_rectangle(x, y, thickness, height, color);
        fill_rectangle(x + width - thickness, y, thickness, height, color);
    }

    void display_company_logo()
    {
        auto *spi = display_spi();
        spi->init(false, false, true, 0);
        // Sonata wires CS register bit 3 to the LCD data pin's output enable.
        // Drive data throughout this write-only session, with CS and reset idle high.
        constexpr uint32_t LcdDataOutputEnable = 1u << 3;
        spi->chipSelects = LcdDataOutputEnable | 0x7;
        Debug::log("LCD: SPI ready (status {})", spi->status);
        MMIO_CAPABILITY(SonataPulseWidthModulation::LcdBacklight, pwm_lcd)
          ->output_set(255, 255);

        spi->reset_assert();
        thread_millisecond_wait(150);
        spi->reset_assert(false);
        thread_millisecond_wait(150);
        Debug::log("LCD: panel reset released");

        displayInterface.handle = nullptr;
        displayInterface.spi_write = display_spi_write;
        displayInterface.gpio_write = display_gpio_write;
        displayInterface.timer_delay = display_delay;
        (void)lcd_st7735_init(&displayContext, &displayInterface);
        Debug::log("LCD: controller initialization sent (status {})", spi->status);
        (void)lcd_st7735_set_orientation(&displayContext, LCD_Rotate180);

        fill_rectangle(0, 0, 160, 128, DisplayBackground);

        // Draw the branded three-node gateway mark in the site palette.
        fill_rectangle(38, 33, 24, 4, DisplayMint);
        fill_rectangle(98, 33, 24, 4, DisplayMint);
        outline_rectangle(18, 25, 20, 20, 3, DisplayMint);
        outline_rectangle(61, 9, 38, 52, 3, DisplayMint);
        outline_rectangle(122, 25, 20, 20, 3, DisplayMint);

        (void)lcd_st7735_set_font(&displayContext, &lucidaConsole_12ptFont);
        (void)lcd_st7735_set_font_colors(
          &displayContext, DisplayBackground, DisplayText);
        (void)lcd_st7735_puts(&displayContext, {30, 76}, "Capability");
        (void)lcd_st7735_puts(&displayContext, {40, 97}, "Networks");
        Debug::log("LCD: logo drawing complete (status {})", spi->status);
    }
#endif
}

int __cheri_compartment("cds_demo") demo_start()
{
    // Start below the log prefix. Serial terminals need CR to align each row.
    Debug::log("\r\n"
               "   ____                   _   _          _\r\n"
               "  / ___|   __ _   _ __   | \\ | |   ___  | |_\r\n"
               " | |      / _` | | '_ \\  |  \\| |  / _ \\ | __|\r\n"
               " | |___  | (_| | | |_) | | |\\  | |  __/ | |_\r\n"
               "  \\____|  \\__,_| | .__/  |_| \\_|  \\___|  \\__|\r\n"
               "                 |_|\r");
#ifdef GATEWAY_SONATA_LCD
    display_company_logo();
#endif
    return 0;
}
