#include "tilt_sensor.h"
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

/* QMI8658 registers (datasheet rev. 0.9, as in Waveshare's SensorLib). */
enum {
    REG_WHO_AM_I = 0x00, WHO_AM_I_VALUE = 0x05,
    REG_CTRL1 = 0x02, CTRL1_ADDR_AUTO_INC = 0x40,
    REG_CTRL2 = 0x03, ACCEL_2G_125HZ = (0 << 4) | 6,
    REG_CTRL7 = 0x08, CTRL7_ACCEL_ON = 0x01,
    REG_AX_L = 0x35,
};
#define LSB_PER_G 16384.0f
#define I2C_TIMEOUT_MS 15

static const char *TAG = "tilt";
static i2c_master_dev_handle_t imu;
static bool probed, running;

static bool write_reg(uint8_t reg, uint8_t value)
{
    uint8_t data[2] = {reg, value};
    return i2c_master_transmit(imu, data, sizeof data, I2C_TIMEOUT_MS) == ESP_OK;
}
static bool read_regs(uint8_t reg, uint8_t *out, size_t size)
{
    return i2c_master_transmit_receive(imu, &reg, 1, out, size, I2C_TIMEOUT_MS) == ESP_OK;
}

static bool probe(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) return false;
    /* Waveshare wires SA0 high on this board (0x6B); 0x6A is the other strap. */
    static const uint8_t addresses[] = {0x6B, 0x6A};
    for (unsigned i = 0; i < sizeof addresses; i++) {
        i2c_device_config_t config = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                      .device_address = addresses[i], .scl_speed_hz = 400000};
        if (i2c_master_bus_add_device(bus, &config, &imu) != ESP_OK) continue;
        uint8_t id = 0;
        if (read_regs(REG_WHO_AM_I, &id, 1) && id == WHO_AM_I_VALUE) {
            ESP_LOGI(TAG, "QMI8658 found at 0x%02x", addresses[i]);
            return true;
        }
        i2c_master_bus_rm_device(imu);
        imu = NULL;
    }
    ESP_LOGW(TAG, "QMI8658 not found");
    return false;
}

bool tilt_sensor_start(void)
{
    if (!probed) { probed = true; probe(); }
    if (!imu) return false;
    if (running) return true;
    running = write_reg(REG_CTRL1, CTRL1_ADDR_AUTO_INC) && write_reg(REG_CTRL2, ACCEL_2G_125HZ) &&
              write_reg(REG_CTRL7, CTRL7_ACCEL_ON);
    if (!running) ESP_LOGW(TAG, "QMI8658 configuration failed");
    return running;
}

void tilt_sensor_stop(void)
{
    if (imu && running) write_reg(REG_CTRL7, 0);
    running = false;
}

bool tilt_sensor_read(float *x, float *y, float *z)
{
    uint8_t raw[6];
    if (!running || !read_regs(REG_AX_L, raw, sizeof raw)) return false;
    float ax = (int16_t)(raw[0] | raw[1] << 8) / LSB_PER_G;
    float ay = (int16_t)(raw[2] | raw[3] << 8) / LSB_PER_G;
    float az = (int16_t)(raw[4] | raw[5] << 8) / LSB_PER_G;
    /* The accelerometer reads the reaction to gravity; turn it into gravity
     * in screen axes. Checked on the 1.75C: the chip's y axis runs opposite
     * to screen x (Waveshare's tilt demo had left and right swapped here),
     * so x and z both flip to keep a right-handed frame. */
    *x = ay;
    *y = ax;
    *z = az;
    return true;
}
