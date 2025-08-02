// ESP32-C3 with ST7735 160x80 display configuration
// Custom setup for ST7735 160x80 display on ESP32-C3

#define USER_SETUP_ID 200

// Define to disable loading of all library fonts
#define DISABLE_ALL_LIBRARY_FONTS

// ST7735 display driver
#define ST7735_DRIVER
#define ST7735_GREENTAB160x80  // For ST7735 160x80 displays

// For ST7735 160x80 display (160 wide, 80 tall)
#define TFT_WIDTH  160
#define TFT_HEIGHT 80

// ESP32-C3 pin definitions
#define TFT_CS   7    // Chip select control pin
#define TFT_DC   10   // Data Command control pin
#define TFT_RST  8    // Reset pin (could connect to Arduino RESET pin)

#define TFT_MOSI 6    // SPI Data out
#define TFT_SCLK 4    // SPI clock

// Optional: Backlight control (if connected)
// #define TFT_BL   5    // LED back-light

// Color order (may need to change if colors are wrong)
#define TFT_RGB_ORDER TFT_BGR  // Change to TFT_RGB if colors are inverted

// Display inversion
#define TFT_INVERSION_OFF

// SPI frequency (can be set up to 27MHz for ST7735)
#define SPI_FREQUENCY  27000000
// #define SPI_FREQUENCY  40000000   // Try this if 27MHz works well

// Optional reduced SPI frequency for reading TFT
#define SPI_READ_FREQUENCY  20000000

// The XPT2046 requires a lower SPI clock rate of 2.5MHz so we define that here:
#define SPI_TOUCH_FREQUENCY  2500000

// Transactions are automatically enabled by the library for an ESP32 
// (to use SPI_TRANSACTION_MISMATCH uncomment the line below)
// #define SPI_TRANSACTION_MISMATCH

// Overlap of ESP32 VSPI/HSPI on pins 0/2/4/5 for SD card
#define ESP32_PARALLEL