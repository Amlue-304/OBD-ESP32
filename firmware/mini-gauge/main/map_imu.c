#include "map_heading.h"
#include "bsp/esp32_s3_touch_amoled_1_75c.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

/* QMI8658 on the board's existing I2C bus. Keep bus reads bounded on the UI
 * tick and leave both sensors idle outside live maps. */
enum { WHO_AM_I=0x00, CTRL1=0x02, CTRL2=0x03, CTRL5=0x06, CTRL7=0x08, AX_L=0x35, I2C_TIMEOUT_MS=4 };
static i2c_master_dev_handle_t sensor;
static bool running;
static int64_t retry_ms, ready_ms;

static bool read_register(uint8_t reg, uint8_t *data, size_t size)
{
    return i2c_master_transmit_receive(sensor,&reg,1,data,size,I2C_TIMEOUT_MS)==ESP_OK;
}

static bool write_register(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg,value};
    return i2c_master_transmit(sensor,data,sizeof data,I2C_TIMEOUT_MS)==ESP_OK;
}

static bool probe(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if(!bus) return false;
    const uint8_t addresses[] = {0x6b,0x6a};
    for(unsigned i=0; i<sizeof addresses; i++){
        i2c_device_config_t config = {.dev_addr_length=I2C_ADDR_BIT_LEN_7,
            .device_address=addresses[i],.scl_speed_hz=400000};
        if(i2c_master_bus_add_device(bus,&config,&sensor)!=ESP_OK) continue;
        uint8_t id;
        if(read_register(WHO_AM_I,&id,1) && id==0x05){
            ESP_LOGI("map_imu","QMI8658 detected at 0x%02x",addresses[i]);
            return true;
        }
        i2c_master_bus_rm_device(sensor);
        sensor = NULL;
    }
    return false;
}

static int16_t le16(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | (uint16_t)p[1]<<8);
}

bool map_imu_read(int64_t now, map_imu_sample *out)
{
    if(!running){
        if(now < retry_ms) return false;
        retry_ms = now+5000;
        if(!sensor && !probe()){
            ESP_LOGW("map_imu","QMI8658 unavailable; using phone course");
            return false;
        }
        /* Address auto-increment, ±4 g and ±256 deg/s, both at 125 Hz. */
        const uint8_t modes[] = {CTRL2,0x16,0x46};
        if(!write_register(CTRL7,0) || !write_register(CTRL1,0x40) ||
           i2c_master_transmit(sensor,modes,sizeof modes,I2C_TIMEOUT_MS)!=ESP_OK ||
           !write_register(CTRL5,0x11) || !write_register(CTRL7,0x03)){
            ESP_LOGW("map_imu","QMI8658 configuration failed; using phone course");
            return false;
        }
        running = true;
        ready_ms = now+100;
    }
    if(now < ready_ms) return false;
    uint8_t data[12];
    if(!read_register(AX_L,data,sizeof data)){
        map_imu_stop();
        retry_ms = now+1000;
        ESP_LOGW("map_imu","Sample read failed; using phone course");
        return false;
    }
    for(unsigned axis=0; axis<3; axis++){
        out->accel_g[axis] = le16(data+2*axis)/8192.f;
        out->gyro_dps[axis] = le16(data+6+2*axis)/128.f;
    }
    return true;
}

void map_imu_stop(void)
{
    if(!running) return;
    write_register(CTRL7,0);
    running = false;
    retry_ms = 0;
}
