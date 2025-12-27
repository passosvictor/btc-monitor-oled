/*
 * ============================================================
 * Projeto: Bitcoin Monitor com ESP32 + OLED SSD1306
 * Autor: Victor Passos
 *
 * Descrição:
 * Este projeto conecta o ESP32 a uma rede Wi-Fi, consulta
 * periodicamente o preço do Bitcoin via API pública (CoinGecko)
 * e exibe as informações em um display OLED SSD1306 utilizando
 * a biblioteca u8g2.
 *
 * O sistema utiliza FreeRTOS com múltiplas tasks:
 *  - Task de heartbeat (LED)
 *  - Task de consulta HTTP do preço do Bitcoin
 *
 * ============================================================
 */

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

/* ===== FreeRTOS ===== */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

/* ===== ESP-IDF Core ===== */
#include "esp_system.h"
#include "esp_wifi.h"
#include "sdkconfig.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"

/* ===== Drivers ===== */
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_err.h"

/* ===== HTTP / JSON ===== */
#include "esp_http_client.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"

/* ===== Display OLED ===== */
#include "u8g2.h"
#include "u8g2_esp32_hal.h"

/* ============================================================
 * Variáveis globais do display
 * ============================================================
 */

/* Estrutura principal do u8g2 */
static u8g2_t u8g2;

/* Tag para logs relacionados ao display */
#define TAG "SSD1306"

/* Pinos I2C utilizados pelo display */
#define I2C_SDA GPIO_NUM_21
#define I2C_SCL GPIO_NUM_22

/* ============================================================
 * Configurações de Wi-Fi
 * ============================================================
 */

/* SSID e senha vêm do menuconfig (Kconfig.projbuild) */
#define WIFI_SSID CONFIG_WIFI_SSID
#define WIFI_PASS CONFIG_WIFI_PASSWORD

/* Número máximo de tentativas de reconexão */
#define MAX_RETRY 5

/* Tag específica para logs do Wi-Fi e heartbeat */
static const char *TAG2 = "btc_wifi_heartbeat";

/* ============================================================
 * Configuração do LED (heartbeat)
 * ============================================================
 */

/* GPIO do LED onboard (ESP32 DevKit normalmente GPIO2) */
#define CONFIG_BLINK_GPIO 2
#define BLINK_GPIO CONFIG_BLINK_GPIO

/* ============================================================
 * API do Bitcoin (CoinGecko)
 * ============================================================
 */

#define BTC_API_URL "https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=usd"

/* ============================================================
 * Event Group do Wi-Fi
 * ============================================================
 */

/* EventGroup para sinalizar status da conexão Wi-Fi */
static EventGroupHandle_t s_wifi_event_group;

/* Bits utilizados no EventGroup */
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

/* Contador de tentativas de conexão */
static int s_retry_num = 0;

/* Variável global para armazenar o preço do Bitcoin */
double price = 0.0;

/* ============================================================
 * Handler de eventos do Wi-Fi
 * ============================================================
 */
static void wifi_event_handler(void *arg,
                               esp_event_base_t event_base,
                               int32_t event_id,
                               void *event_data)
{
    /* Evento disparado quando o Wi-Fi STA inicia */
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG2, "Wi-Fi start: tentando conectar...");
        esp_wifi_connect();

    /* Evento disparado quando ocorre desconexão */
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {

        if (s_retry_num < MAX_RETRY) {
            ESP_LOGW(TAG2, "Conexão perdida, tentando novamente... (%d)", s_retry_num + 1);
            esp_wifi_connect();
            s_retry_num++;
        } else {
            ESP_LOGE(TAG2, "Falha ao conectar após %d tentativas", MAX_RETRY);
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }

        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

    /* Evento disparado quando o ESP32 obtém IP */
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;

        ESP_LOGI(TAG2, "Conectado! IP obtido: " IPSTR,
                 IP2STR(&event->ip_info.ip));

        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/* ============================================================
 * Inicialização do Wi-Fi em modo STA
 * ============================================================
 */
static void wifi_init_sta(void)
{
    /* Cria o EventGroup */
    s_wifi_event_group = xEventGroupCreate();

    /* Inicializações básicas da stack de rede */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    /* Configuração padrão do Wi-Fi */
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    /* Registro dos handlers de eventos */
    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(WIFI_EVENT,
                                             ESP_EVENT_ANY_ID,
                                             &wifi_event_handler,
                                             NULL,
                                             NULL));

    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(IP_EVENT,
                                             IP_EVENT_STA_GOT_IP,
                                             &wifi_event_handler,
                                             NULL,
                                             NULL));

    /* Estrutura de configuração do Wi-Fi */
    wifi_config_t wifi_config = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };

    /* Copia SSID e senha configurados via menuconfig */
    strncpy((char *)wifi_config.sta.ssid,
            WIFI_SSID,
            sizeof(wifi_config.sta.ssid));

    strncpy((char *)wifi_config.sta.password,
            WIFI_PASS,
            sizeof(wifi_config.sta.password));

    /* Inicializa Wi-Fi em modo Station */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG2, "wifi_init_sta finalizado, aguardando conexão...");

    /* Aguarda conexão ou falha (timeout de 15s) */
    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(15000)
    );

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG2, "Wi-Fi conectado ao SSID:%s", WIFI_SSID);
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGE(TAG2, "Não foi possível conectar ao Wi-Fi");
    } else {
        ESP_LOGW(TAG2, "Timeout aguardando conexão Wi-Fi");
    }
}

/* ============================================================
 * Task de heartbeat (LED)
 * ============================================================
 */
static void heartbeat_task(void *pvParameters)
{
    bool led_on = false;

    /* Configuração do GPIO do LED */
    gpio_reset_pin(BLINK_GPIO);
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(BLINK_GPIO, 0);

    ESP_LOGI(TAG2, "Heartbeat task iniciada no GPIO %d", BLINK_GPIO);

    for (;;) {
        EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);

        if (bits & WIFI_CONNECTED_BIT) {
            /* Wi-Fi conectado: pisca a cada 1 segundo */
            led_on = !led_on;
            gpio_set_level(BLINK_GPIO, led_on ? 1 : 0);
            vTaskDelay(pdMS_TO_TICKS(1000));
        } else {
            /* Wi-Fi desconectado: LED desligado */
            gpio_set_level(BLINK_GPIO, 0);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

/* ============================================================
 * Parse do JSON retornado pela API
 * Esperado: {"bitcoin":{"usd":12345.67}}
 * ============================================================
 */
static bool parse_btc_price(const char *json, double *out_price)
{
    if (!json || !out_price) {
        return false;
    }

    cJSON *root = cJSON_Parse(json);
    if (!root) {
        ESP_LOGW(TAG2, "Falha ao fazer parse do JSON");
        return false;
    }

    cJSON *btc = cJSON_GetObjectItemCaseSensitive(root, "bitcoin");
    if (!cJSON_IsObject(btc)) {
        cJSON_Delete(root);
        return false;
    }

    cJSON *usd = cJSON_GetObjectItemCaseSensitive(btc, "usd");
    if (!cJSON_IsNumber(usd)) {
        cJSON_Delete(root);
        return false;
    }

    *out_price = usd->valuedouble;
    cJSON_Delete(root);
    return true;
}

/* ============================================================
 * Handler de eventos do HTTP Client
 * ============================================================
 */
#define HTTP_RECV_BUF_LEN 512

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data) {

        char *buffer = (char *) evt->user_data;
        size_t cur_len = strlen(buffer);
        size_t copy_len = evt->data_len;

        if (cur_len + copy_len >= HTTP_RECV_BUF_LEN) {
            copy_len = HTTP_RECV_BUF_LEN - 1 - cur_len;
        }

        if (copy_len > 0) {
            memcpy(buffer + cur_len, evt->data, copy_len);
            buffer[cur_len + copy_len] = '\0';
        }
    }
    return ESP_OK;
}

/* ============================================================
 * Formatação do preço (estilo brasileiro)
 * ============================================================
 */
static void format_price_brl_style(double price, char *out, size_t out_size)
{
    int value = (int)price;
    char temp[16];
    snprintf(temp, sizeof(temp), "%d", value);

    int len = strlen(temp);
    char with_sep[16];
    int j = 0;

    for (int i = 0; i < len; i++) {
        with_sep[j++] = temp[i];
        int digits_left = len - i - 1;
        if (digits_left > 0 && digits_left % 3 == 0) {
            with_sep[j++] = '.';
        }
    }

    with_sep[j] = '\0';
    snprintf(out, out_size, "    %s", with_sep);
}

/* ============================================================
 * Task responsável por buscar o preço do Bitcoin
 * ============================================================
 */
static void btc_price_task(void *pvParameters)
{
    char recv_buf[HTTP_RECV_BUF_LEN];

    for (;;) {

        EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);

        if (!(bits & WIFI_CONNECTED_BIT)) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        memset(recv_buf, 0, sizeof(recv_buf));

        esp_http_client_config_t config = {
            .url = BTC_API_URL,
            .method = HTTP_METHOD_GET,
            .event_handler = http_event_handler,
            .user_data = recv_buf,
            .disable_auto_redirect = true,
            .crt_bundle_attach = esp_crt_bundle_attach,
        };

        esp_http_client_handle_t client = esp_http_client_init(&config);

        if (client == NULL) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        esp_err_t err = esp_http_client_perform(client);

        if (err == ESP_OK) {

            int status = esp_http_client_get_status_code(client);

            if (status == 200) {

                if (parse_btc_price(recv_buf, &price)) {

                    char buf[32];
                    format_price_brl_style(price, buf, sizeof(buf));

                    u8g2_ClearBuffer(&u8g2);

                    u8g2_SetFont(&u8g2, u8g2_font_8x13B_tf);
                    u8g2_DrawStr(&u8g2, 0, 12, "BITCOIN MONITOR");
                    u8g2_DrawStr(&u8g2, 0, 28, " BTC-U$D PRICE");

                    u8g2_SetFont(&u8g2, u8g2_font_9x18B_tf);
                    u8g2_DrawStr(&u8g2, 0, 44, buf);

                    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
                    u8g2_DrawLine(&u8g2, 0, 55, 127, 55);

                    u8g2_SendBuffer(&u8g2);
                }
            }
        }

        esp_http_client_cleanup(client);
        vTaskDelay(pdMS_TO_TICKS(20000));
    }
}

/* ============================================================
 * Função principal da aplicação
 * ============================================================
 */
void app_main(void)
{
    ESP_LOGI(TAG, "Inicializando display SSD1306");

    /* Inicialização do HAL do u8g2 */
    u8g2_esp32_hal_t hal = {
        .i2c_port = I2C_NUM_0,
        .sda = I2C_SDA,
        .scl = I2C_SCL,
        .reset = GPIO_NUM_NC
    };

    u8g2_esp32_hal_init(&hal);

    /* Configuração do display SSD1306 */
    u8g2_Setup_ssd1306_i2c_128x64_noname_f(
        &u8g2,
        U8G2_R0,
        u8g2_esp32_i2c_cb,
        u8g2_esp32_delay_cb
    );

    u8g2_SetI2CAddress(&u8g2, 0x3C << 1);
    u8g2_InitDisplay(&u8g2);
    u8g2_SetPowerSave(&u8g2, 0);

    /* Inicialização da NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Inicialização do Wi-Fi */
    wifi_init_sta();

    /* Tela inicial */
    u8g2_ClearBuffer(&u8g2);
    u8g2_SetFont(&u8g2, u8g2_font_8x13B_tf);
    u8g2_DrawStr(&u8g2, 0, 12, "BITCOIN MONITOR");
    u8g2_DrawStr(&u8g2, 0, 28, "BTC-U$D PRICE:");
    u8g2_DrawStr(&u8g2, 0, 44, "Loading...");
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
    u8g2_DrawLine(&u8g2, 0, 55, 127, 55);
    u8g2_SendBuffer(&u8g2);

    /* Criação das tasks */
    xTaskCreate(heartbeat_task, "heartbeat_task", 2048, NULL, 5, NULL);
    xTaskCreate(btc_price_task, "btc_price_task", 4096, NULL, 5, NULL);

    /* Loop principal vazio (app_main não deve retornar) */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}