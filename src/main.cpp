#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// Thêm định nghĩa cho sprite
#define LGFX_USE_V1

// Cấu hình LovyanGFX cho ESP32-C3 với ST7789 172x320 (1.47 inch)
class LGFX : public lgfx::LGFX_Device
{
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI _bus_instance;

public:
  LGFX(void)
  {
    // Cấu hình SPI Bus
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 3;       // ST7789P3 thường hoạt động tốt với SPI mode 3
      cfg.freq_write = 40000000;  // Tăng tốc độ lên 40MHz cho ST7789P3
      cfg.freq_read  = 16000000;
      cfg.spi_3wire  = true;
      cfg.use_lock   = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO; // Kích hoạt DMA
      cfg.pin_sclk = 4;    // SCK
      cfg.pin_mosi = 6;    // SDA
      cfg.pin_miso = -1;   // Không sử dụng
      cfg.pin_dc   = 3;   // DC/RS
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }

    // Cấu hình Panel cho màn hình ST7789P3 1.47" 172x320
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs           = 7;     // CS
      cfg.pin_rst          = 10;    // RST
      cfg.pin_busy         = -1;
      cfg.panel_width      = 172;   // Kích thước vật lý
      cfg.panel_height     = 320;   // Kích thước vật lý
      cfg.offset_x         = 34;    // Offset đặc trưng cho ST7789P3
      cfg.offset_y         = 0;     // Không cần offset Y
      cfg.offset_rotation  = 1;     // Điều chỉnh theo ST7789P3
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = false;
      cfg.invert           = true;  // ST7789P3 thường cần đảo ngược màu
      cfg.rgb_order        = true;  // RGB order cho ST7789P3
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = true;

      _panel_instance.config(cfg);
    }

    setPanel(&_panel_instance);
  }
};

static LGFX tft;
LGFX_Sprite sprite(&tft); // Tạo sprite buffer để giảm hiện tượng nhấp nháy

// Cấu hình I2C và MPU6050
Adafruit_MPU6050 mpu;
#define MPU_I2C_SDA 8  // Chân SDA cho MPU6050
#define MPU_I2C_SCL 9  // Chân SCL cho MPU6050
#define BLK_PIN 1      // Chân BLK để điều khiển đèn nền

// Hằng số và biến toàn cục
#define MAX_BALLS 20
#define BALL_RADIUS 10
#define GRAVITY_FACTOR 0.4    // Tăng từ 0.2 lên 0.4 để quả bóng di chuyển nhanh hơn khi nghiêng
#define SHAKE_THRESHOLD 10.0  // Giảm ngưỡng phát hiện lắc để tăng độ nhạy
#define SHAKE_IMPULSE 8.0     // Tăng từ 5.0 lên 8.0 để quả bóng di chuyển nhanh hơn khi lắc
#define COLLISION_DAMPING 0.8

// Cấu trúc dữ liệu cho quả bóng
struct Ball {
  float x, y;         // Vị trí
  float vx, vy;       // Vận tốc
  float mass;         // Khối lượng (ảnh hưởng đến va chạm)
  int size;           // Kích thước (đường kính)
  bool render;        // Cờ để xác định có cần vẽ lại không
};

// Mảng chứa các quả bóng
Ball balls[MAX_BALLS];
int activeBalls = MAX_BALLS; // Luôn hiển thị tất cả 15 quả bóng

// Các biến thời gian
unsigned long lastUpdate = 0;
unsigned long lastMpuRead = 0;
unsigned long lastColorChange = 0;

// Các biến cho MPU6050
sensors_event_t a, g, temp;
float tiltX = 0, tiltY = 0;
float lastAccelX = 0, lastAccelY = 0, lastAccelZ = 0; // Giá trị gia tốc lần trước
float deltaAccelX = 0, deltaAccelY = 0, deltaAccelZ = 0; // Thay đổi gia tốc
bool mpuInitialized = false;
bool isShaking = false; // Trạng thái đang lắc
bool textNeedsUpdate = true; // Biến toàn cục để kiểm soát việc cập nhật vùng văn bản

// Kiểm tra va chạm giữa hai quả bóng
bool checkCollision(Ball &a, Ball &b) {
  float dx = a.x - b.x;
  float dy = a.y - b.y;
  float distance = sqrt(dx * dx + dy * dy);
  return distance < (a.size / 2 + b.size / 2);
}

// Xử lý va chạm giữa hai quả bóng
void handleCollision(Ball &a, Ball &b) {
  float dx = b.x - a.x;
  float dy = b.y - a.y;
  float distance = sqrt(dx * dx + dy * dy);
  
  // Tránh chia cho 0
  if (distance == 0) return;
  
  // Chuẩn hóa vector khoảng cách
  float nx = dx / distance;
  float ny = dy / distance;
  
  // Tính toán vận tốc tương đối
  float dvx = b.vx - a.vx;
  float dvy = b.vy - a.vy;
  
  // Tính lượng động lượng truyền
  float impulse = 2.0 * (dvx * nx + dvy * ny) / (a.mass + b.mass);
  
  // Áp dụng thay đổi vận tốc với hệ số giảm chấn
  a.vx += impulse * b.mass * nx * COLLISION_DAMPING;
  a.vy += impulse * b.mass * ny * COLLISION_DAMPING;
  b.vx -= impulse * a.mass * nx * COLLISION_DAMPING;
  b.vy -= impulse * a.mass * ny * COLLISION_DAMPING;
  
  // Đẩy các bóng ra khỏi nhau để tránh dính vào nhau
  float overlap = (a.size / 2 + b.size / 2) - distance;
  if (overlap > 0) {
    a.x -= nx * overlap / 2;
    a.y -= ny * overlap / 2;
    b.x += nx * overlap / 2;
    b.y += ny * overlap / 2;
  }
  
  // Đánh dấu cả hai quả bóng cần vẽ lại
  a.render = true;
  b.render = true;
}

// Khởi tạo các quả bóng
void initBalls() {
  for (int i = 0; i < MAX_BALLS; i++) {
    // Khởi tạo vị trí ngẫu nhiên
    float x = random(20, tft.width() - 20);
    float y = random(30, tft.height() - 20);
    
    // Khởi tạo vận tốc ngẫu nhiên
    float vx = random(-30, 30) / 10.0;
    float vy = random(-30, 30) / 10.0;
    
    // Đảm bảo vận tốc không quá nhỏ
    if (abs(vx) < 0.5) vx = (vx < 0) ? -0.5 : 0.5;
    if (abs(vy) < 0.5) vy = (vy < 0) ? -0.5 : 0.5;
    
    // Khởi tạo kích thước và khối lượng ngẫu nhiên
    int size = random(15, 25);
    float mass = size / 10.0; // Khối lượng tỉ lệ với kích thước
    
    // Khởi tạo quả bóng
    balls[i] = {x, y, vx, vy, mass, size, true};
  }
}

// Cập nhật vị trí và xử lý va chạm của các quả bóng
void updateBalls() {
  // Áp dụng lực trọng trường từ dữ liệu MPU6050
  float gravityX = tiltX * GRAVITY_FACTOR;
  float gravityY = tiltY * GRAVITY_FACTOR;
  
  // Vẽ đường biên rõ ràng ngăn cách khu vực văn bản và khu vực chơi
  tft.drawFastHLine(0, 20, tft.width(), TFT_DARKGREY);
  
  // Khu vực văn bản chỉ được cập nhật khi hiển thị FPS mỗi giây
  // Bỏ hiển thị số quả bóng để giảm nhấp nháy
  if (isShaking && !textNeedsUpdate) {
    // Hiển thị trạng thái lắc khi cần thiết - căn giữa
    tft.fillRect(0, 0, tft.width(), 20, TFT_BLACK);
    
    // Vẽ lại đường biên
    tft.drawFastHLine(0, 20, tft.width(), TFT_DARKGREY);
    
    if (isShaking) {
      const char* shakeText = "[SHAKING]";
      int textWidth = strlen(shakeText) * 6; // Ước tính chiều rộng văn bản
      int centerX = (tft.width() - textWidth) / 2;
      
      tft.setTextColor(TFT_WHITE);
      tft.setCursor(centerX, 5);
      tft.print(shakeText);
    }
  }
  
  // Xử lý và cập nhật vị trí của các quả bóng
  for (int i = 0; i < activeBalls; i++) {
    // Áp dụng trọng lực nếu không trong trạng thái lắc
    if (!isShaking) {
      balls[i].vx += gravityX;
      balls[i].vy += gravityY;
    }
    
    // Cập nhật vị trí
    balls[i].x += balls[i].vx;
    balls[i].y += balls[i].vy;
    
    // Kiểm tra va chạm với biên
    float radius = balls[i].size / 2;
    
    // Va chạm biên ngang
    if (balls[i].x - radius < 0) {
      balls[i].x = radius;
      balls[i].vx = -balls[i].vx * COLLISION_DAMPING;
    } else if (balls[i].x + radius > tft.width()) {
      balls[i].x = tft.width() - radius;
      balls[i].vx = -balls[i].vx * COLLISION_DAMPING;
    }
    
    // Va chạm biên dọc
    if (balls[i].y - radius < 21) { // Tránh vùng văn bản phía trên và đường biên (y=20)
      balls[i].y = 21 + radius;
      balls[i].vy = -balls[i].vy * COLLISION_DAMPING;
    } else if (balls[i].y + radius > tft.height()) {
      balls[i].y = tft.height() - radius;
      balls[i].vy = -balls[i].vy * COLLISION_DAMPING;
    }
    
    // Áp dụng ma sát nhẹ khi không trong trạng thái lắc
    if (!isShaking) {
      balls[i].vx *= 0.995;
      balls[i].vy *= 0.995;
    }
    
    // Đánh dấu cần vẽ lại
    balls[i].render = true;
  }
  
  // Xử lý va chạm giữa các quả bóng
  for (int i = 0; i < activeBalls; i++) {
    for (int j = i + 1; j < activeBalls; j++) {
      if (checkCollision(balls[i], balls[j])) {
        handleCollision(balls[i], balls[j]);
      }
    }
  }
  
  // Xóa sprite buffer
  sprite.fillSprite(TFT_BLACK);
  
  // Vẽ tất cả các quả bóng vào sprite buffer
  for (int i = 0; i < activeBalls; i++) {
    if (balls[i].render) {
      // Vẽ quả bóng đỏ vào sprite buffer (điều chỉnh tọa độ Y)
      int radius = balls[i].size / 2;
      sprite.fillCircle(balls[i].x, balls[i].y - 21, radius, TFT_RED);
      
      balls[i].render = false;
    }
  }
  
  // Đẩy sprite buffer lên màn hình chỉ một lần (giảm nhấp nháy)
  sprite.pushSprite(0, 21);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32-C3 ST7789P3 Display Test with MPU6050 ===");
  
  // Cấu hình chân điều khiển đèn nền
  pinMode(BLK_PIN, OUTPUT);
  digitalWrite(BLK_PIN, HIGH); // Bật đèn nền
  
  // Khởi tạo I2C cho MPU6050
  Wire.begin(MPU_I2C_SDA, MPU_I2C_SCL);
  
  // Khởi tạo MPU6050
  Serial.println("Initializing MPU6050...");
  if (mpu.begin(0x68, &Wire)) {
    Serial.println("MPU6050 initialized successfully");
    mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
    mpu.setGyroRange(MPU6050_RANGE_500_DEG);
    mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
    mpuInitialized = true;
  } else {
    Serial.println("Failed to initialize MPU6050!");
    // Tiếp tục chạy mà không có MPU
  }
  
  // Khởi tạo display
  tft.init();
  
  // Cài đặt các lệnh khởi tạo đặc biệt cho ST7789P3
  tft.startWrite();
  
  tft.writeCommand(0x11); // Sleep Out
  delay(120);
  
  tft.writeCommand(0x36); // Memory Data Access Control
  tft.writeData(0x00);    // Thiết lập hướng hiển thị
  
  tft.writeCommand(0x3A); // Interface Pixel Format
  tft.writeData(0x05);    // 16 bit/pixel
  
  tft.writeCommand(0xB2); // Porch Setting
  tft.writeData(0x0C);
  tft.writeData(0x0C);
  tft.writeData(0x00);
  tft.writeData(0x33);
  tft.writeData(0x33);
  
  tft.writeCommand(0xB7); // Gate Control
  tft.writeData(0x35);
  
  tft.writeCommand(0xBB); // VCOM Setting
  tft.writeData(0x32);    // Điều chỉnh giá trị VCOM cho ST7789P3
  
  tft.writeCommand(0xC0); // LCM Control
  tft.writeData(0x2C);
  
  tft.writeCommand(0xC2); // VDV and VRH Command Enable
  tft.writeData(0x01);
  
  tft.writeCommand(0xC3); // VRH Set
  tft.writeData(0x15);    // Điều chỉnh điện áp cho ST7789P3
  
  tft.writeCommand(0xC4); // VDV Set
  tft.writeData(0x20);
  
  tft.writeCommand(0xC6); // Frame Rate Control
  tft.writeData(0x0F);    // 60Hz
  
  tft.writeCommand(0xD0); // Power Control 1
  tft.writeData(0xA4);
  tft.writeData(0xA1);
  
  tft.writeCommand(0x21); // Display Inversion On
  
  tft.writeCommand(0x29); // Display On
  
  tft.endWrite();
  delay(100);
  
  tft.setRotation(1); // Portrait mode 172x320
  
  // Khởi tạo sprite buffer cho double buffering
  sprite.setColorDepth(16); // Độ sâu màu 16-bit - giống với màn hình
  sprite.createSprite(tft.width(), tft.height() - 21); // Kích thước sprite cho vùng hiển thị bóng
  sprite.fillSprite(TFT_BLACK); // Xóa sprite
  
  Serial.printf("Display initialized: %dx%d pixels\n", tft.width(), tft.height());
  
  // Khởi tạo các quả bóng
  tft.fillScreen(TFT_BLACK);
  
  // Chuẩn bị khu vực hiển thị FPS
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(1);
  
  initBalls();
  lastUpdate = millis();
  lastMpuRead = millis();
  lastColorChange = millis();
  
  Serial.println("=== Animation Mode Started ===");
  
  // Ổn định giá trị tilt ban đầu
  if (mpuInitialized) {
    mpu.getEvent(&a, &g, &temp);
    
    // Đổi trục x và y cho phù hợp với hướng màn hình
    tiltX = -a.acceleration.y / 9.8; // Đảo ngược trục X
    tiltY = -a.acceleration.x / 9.8; // Giá trị khoảng -1 đến 1
    
    // Khởi tạo giá trị gia tốc ban đầu
    lastAccelX = a.acceleration.x;
    lastAccelY = a.acceleration.y;
    lastAccelZ = a.acceleration.z;
  }
}

void loop() {
  unsigned long now = millis();
  
  // Đọc dữ liệu từ MPU6050 (khoảng 50Hz)
  if (mpuInitialized && now - lastMpuRead > 20) {
    lastMpuRead = now;
    
    mpu.getEvent(&a, &g, &temp);
    
    // Chuyển đổi giá trị tăng tốc thành góc nghiêng
    // Đổi trục x và y để phù hợp với hướng màn hình
    tiltX = -a.acceleration.y / 9.8; // Đảo ngược trục X để sửa hướng di chuyển
    tiltY = -a.acceleration.x / 9.8; // Giá trị khoảng -1 đến 1
    
    // Giới hạn giá trị tilt
    tiltX = constrain(tiltX, -1.0, 1.0);
    tiltY = constrain(tiltY, -1.0, 1.0);
    
    // Tính toán sự thay đổi gia tốc (Jerk - đạo hàm của gia tốc)
    deltaAccelX = a.acceleration.x - lastAccelX;
    deltaAccelY = a.acceleration.y - lastAccelY;
    deltaAccelZ = a.acceleration.z - lastAccelZ;
    
    // Lưu lại giá trị gia tốc hiện tại cho lần sau
    lastAccelX = a.acceleration.x;
    lastAccelY = a.acceleration.y;
    lastAccelZ = a.acceleration.z;
    
    // Tính giá trị lắc dựa trên thay đổi gia tốc (độ lớn của vector jerk)
    // Chú ý: Tăng trọng số cho deltaAccelY (tương ứng với trục X vật lý) để cải thiện phát hiện lắc ngang
    float shakeValue = sqrt(deltaAccelX*deltaAccelX + deltaAccelY*deltaAccelY*1.5 + deltaAccelZ*deltaAccelZ);
    
    // Kiểm tra có đang lắc mạnh không
    if (shakeValue > SHAKE_THRESHOLD) {
      // Nếu đã lâu từ lần phát hiện lắc gần nhất (để tránh phát hiện liên tục)
      if (now - lastColorChange > 200) { // Giảm thời gian trễ để phản ứng nhanh hơn
        lastColorChange = now;
        isShaking = true; // Đánh dấu đang trong trạng thái lắc
        
        // Ghi log phát hiện lắc
        Serial.printf("Shake detected: %.2f, Delta: X=%.2f, Y=%.2f, Z=%.2f\n", 
                     shakeValue, deltaAccelX, deltaAccelY, deltaAccelZ);
        Serial.printf("  -> Applied forces: X=%.2f, Y=%.2f (shake factor: 2.0, max speed: 20.0)\n",
                     -deltaAccelY * SHAKE_IMPULSE * 2.0 / 9.8, -deltaAccelX * SHAKE_IMPULSE * 2.0 / 9.8);
        
        // Áp dụng lực lắc cho tất cả các quả bóng
        for (int i = 0; i < activeBalls; i++) {
          // Áp dụng lực tỷ lệ với sự thay đổi gia tốc
          // Nhân với SHAKE_IMPULSE để điều chỉnh cường độ lực - đảm bảo cả hai trục hoạt động như nhau
          // Khi lắc ngang (X-axis), deltaAccelY thay đổi - tác động vào vx
          // Khi lắc dọc (Y-axis), deltaAccelX thay đổi - tác động vào vy
          
          // Áp dụng một lực cân bằng cho cả hai trục để đảm bảo hiệu ứng đồng đều
          float forceX = (-deltaAccelY * SHAKE_IMPULSE / 9.8) * 2.0; // Tăng cường độ cho trục X (từ 1.5 lên 2.0)
          float forceY = (-deltaAccelX * SHAKE_IMPULSE / 9.8) * 2.0; // Tăng cường độ cho trục Y (từ 1.5 lên 2.0)
          
          balls[i].vx += forceX;
          balls[i].vy += forceY;
          
          // Thêm yếu tố ngẫu nhiên để tạo hiệu ứng hỗn độn
          if (random(100) < 40) { // Tăng từ 30% lên 40% cơ hội thêm nhiễu ngẫu nhiên
            balls[i].vx += random(-30, 30) / 10.0; // Tăng cường độ nhiễu ngẫu nhiên (từ -20,20 lên -30,30)
            balls[i].vy += random(-30, 30) / 10.0;
          }
          
          // Giới hạn tốc độ tối đa
          float maxSpeed = 20.0; // Tăng từ 15.0 lên 20.0 để cho phép tốc độ cao hơn
          float currentSpeed = sqrt(balls[i].vx*balls[i].vx + balls[i].vy*balls[i].vy);
          if (currentSpeed > maxSpeed) {
            float scale = maxSpeed / currentSpeed;
            balls[i].vx *= scale;
            balls[i].vy *= scale;
          }
        }
      }
    } else {
      // Nếu không còn lắc nữa
      if (isShaking && shakeValue < SHAKE_THRESHOLD/2) {
        isShaking = false;
      }
    }
  }
  
  // Cập nhật vị trí và vẽ các quả bóng (khoảng 60Hz)
  if (now - lastUpdate > 16) {
    lastUpdate = now;
    updateBalls();
    
    // Hiển thị FPS và thông tin cảm biến (cập nhật ít thường xuyên hơn)
    static unsigned long fpsTime = 0;
    static int frameCount = 0;
    frameCount++;
    
    if (now - fpsTime >= 1000) {
      float fps = frameCount;
      frameCount = 0;
      fpsTime = now;
      
      // Hiển thị thông tin FPS và góc nghiêng (vẫn giữ trong khu vực văn bản)
      // Chỉ cập nhật vùng cần thiết cho thông tin FPS
      // Xóa toàn bộ khu vực văn bản để đảm bảo không còn vệt màu
      tft.fillRect(0, 0, tft.width(), 20, TFT_BLACK);
      // Vẽ lại đường biên
      tft.drawFastHLine(0, 20, tft.width(), TFT_DARKGREY);
      
      // Chuẩn bị text FPS để căn giữa
      char fpsText[32]; // Buffer đủ lớn cho văn bản
      sprintf(fpsText, "FPS:%d X:%.1f Y:%.1f", (int)fps, tiltX, tiltY);
      
      // Tính toán chiều rộng văn bản (ước tính dựa trên số ký tự và cỡ chữ)
      int textWidth = strlen(fpsText) * 6; // Với font mặc định, mỗi ký tự rộng khoảng 6 pixel
      int centerX = (tft.width() - textWidth) / 2;
      
      tft.setTextColor(TFT_WHITE);
      tft.setCursor(centerX, 5);
      tft.print(fpsText);
      
      Serial.printf("FPS: %d, TiltX: %.2f, TiltY: %.2f, Balls: %d\n", 
                   (int)fps, tiltX, tiltY, activeBalls);
    }
  }
}
