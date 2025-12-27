#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"

#include "driver/gpio.h"
#include "sdkconfig.h"

#include "esp_http_client.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_log.h"
#include "esp_err.h"

#include "u8g2.h"
#include "u8g2_esp32_hal.h"

static u8g2_t u8g2;
#define TAG "SSD1306"
#define I2C_SDA GPIO_NUM_21
#define I2C_SCL GPIO_NUM_22

/*========= CONFIGURAÇÕES DE WI-FI ========= */
#define WIFI_SSID      "BEATRIZ"
#define WIFI_PASS      "5161651616"
#define MAX_RETRY      5
static const char *TAG2 = "btc_wifi_heartbeat";

/* ========= CONFIGURAÇÃO DO LED ========= */
#define CONFIG_BLINK_GPIO 2   // GPIO2 é o LED azul 
#define BLINK_GPIO CONFIG_BLINK_GPIO

/* ========= API DO BITCOIN (CoinGecko) ========= */
#define BTC_API_URL "https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=usd"

/* Event group para sinalizar status do Wi-Fi */
static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static int s_retry_num = 0;
double price = 0.0;

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG2, "Wi-Fi start: tentando conectar...");
        esp_wifi_connect();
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
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
        ESP_LOGI(TAG2, "Conectado! IP obtido: " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/* ======== INICIALIZAÇÃO DO WI-FI STA ======== */
static void wifi_init_sta(void)
{
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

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

    wifi_config_t wifi_config = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };

    /* Copia SSID e senha para a struct */
    strncpy((char *)wifi_config.sta.ssid, WIFI_SSID, sizeof(wifi_config.sta.ssid));
    strncpy((char *)wifi_config.sta.password, WIFI_PASS, sizeof(wifi_config.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG2, "wifi_init_sta finalizado, aguardando conexão...");

    /* Opcional: bloquear até primeira conexão ou falha (timeout 15s) */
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
        ESP_LOGE(TAG2, "Não foi possível conectar ao Wi-Fi (verifique SSID/Senha)");
    } else {
        ESP_LOGW(TAG2, "Timeout aguardando conexão Wi-Fi");
    }
}

/* ======== TASK DO HEARTBEAT (LED) ======== */
static void heartbeat_task(void *pvParameters)
{
    bool led_on = false;

    gpio_reset_pin(BLINK_GPIO);
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(BLINK_GPIO, 0);

    ESP_LOGI(TAG2, "Heartbeat task iniciada no GPIO %d", BLINK_GPIO);

    for (;;) {
        EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);

        if (bits & WIFI_CONNECTED_BIT) {
            /* Conectado: pisca a cada 1 segundo */
            led_on = !led_on;
            gpio_set_level(BLINK_GPIO, led_on ? 1 : 0);
            ESP_LOGD(TAG2, "Wi-Fi OK, LED = %d", led_on ? 1 : 0);
            vTaskDelay(pdMS_TO_TICKS(1000));
        } else {
            /* Não conectado: mantém LED apagado (poderia ter padrão diferente se quiser) */
            gpio_set_level(BLINK_GPIO, 0);
            ESP_LOGD(TAG2, "Wi-Fi OFF, LED apagado");
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

/* ======== PARSE DO JSON: {"bitcoin":{"usd":12345.67}} ======== */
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
        ESP_LOGW(TAG2, "Campo 'bitcoin' não encontrado ou não é objeto");
        return false;
    }

    cJSON *usd = cJSON_GetObjectItemCaseSensitive(btc, "usd");
    if (!cJSON_IsNumber(usd)) {
        cJSON_Delete(root);
        ESP_LOGW(TAG2, "Campo 'usd' não encontrado ou não é número");
        return false;
    }

    *out_price = usd->valuedouble;
    cJSON_Delete(root);
    return true;
}

/* ======== EVENT HANDLER DO HTTP CLIENT ========
 * Só acumula o corpo da resposta em um buffer passado via user_data.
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


static void format_price_brl_style(double price, char *out, size_t out_size)
{
    // Pega só a parte inteira do preço
    int value = (int)price;

    // Converte para string simples (sem separador)
    char temp[16];
    snprintf(temp, sizeof(temp), "%d", value);

    int len = strlen(temp);
    char with_sep[16];
    int j = 0;

    // Insere '.' como separador de milhar
    for (int i = 0; i < len; i++) {
        with_sep[j++] = temp[i];

        int digits_left = len - i - 1;
        if (digits_left > 0 && digits_left % 3 == 0) {
            with_sep[j++] = '.';
        }
    }
    with_sep[j] = '\0';

    // Monta a string final: "PRICE 90.650"
    snprintf(out, out_size, "PRICE: %s", with_sep);
}

/* ======== TASK PARA BUSCAR PREÇO DO BITCOIN PERIODICAMENTE ======== */
static void btc_price_task(void *pvParameters)
{
    char recv_buf[HTTP_RECV_BUF_LEN];

    for (;;) {
        EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);

        if (!(bits & WIFI_CONNECTED_BIT)) {
            ESP_LOGW(TAG2, "Sem Wi-Fi, aguardando para consultar BTC...");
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
            .crt_bundle_attach = esp_crt_bundle_attach,  // usa bundle de CAs do IDF
        };

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == NULL) {
            ESP_LOGE(TAG2, "Falha ao inicializar HTTP client");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        ESP_LOGI(TAG2, "Fazendo requisição HTTP para preço do BTC...");
        esp_err_t err = esp_http_client_perform(client);

        if (err == ESP_OK) {
            int status = esp_http_client_get_status_code(client);
            ESP_LOGI(TAG2, "HTTP GET status = %d", status);
            ESP_LOGI(TAG2, "Resposta bruta: %s", recv_buf);

            if (status == 200) {
                if (parse_btc_price(recv_buf, &price)) {
                    ESP_LOGI(TAG2, "Preço BTC/USD = %.2f", price);
                    char buf[32];
                    format_price_brl_style(price, buf, sizeof(buf));

                    u8g2_ClearBuffer(&u8g2);

                    /*u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);*/
                    u8g2_SetFont(&u8g2, u8g2_font_8x13B_tf);
                    u8g2_DrawStr(&u8g2, 0, 12, "BITCOIN MONITOR");
                    u8g2_DrawStr(&u8g2, 0, 28, "BTC-U$D PRICE:");
                    
                    u8g2_SetFont(&u8g2, u8g2_font_9x18B_tf);
                    u8g2_DrawStr(&u8g2, 0, 44, buf);
                    

                    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
                    u8g2_DrawLine(&u8g2, 0, 55, 127, 55);
                    
                    u8g2_SendBuffer(&u8g2);
                    
                } else {
                    ESP_LOGW(TAG2, "Não consegui interpretar o JSON de preço");
                }
            } else {
                ESP_LOGW(TAG2, "Status HTTP diferente de 200, não processando JSON");
            }
        } else {
            ESP_LOGE(TAG2, "Erro na requisição HTTP: %s", esp_err_to_name(err));
        }

        esp_http_client_cleanup(client);

        /* Evita spam na API: 1 consulta a cada 20 segundos */
        vTaskDelay(pdMS_TO_TICKS(20000));
    }
}


void app_main(void)
{
     ESP_LOGI(TAG, "Inicializando display SSD1306");

    // HAL do u8g2
    u8g2_esp32_hal_t hal = {
        .i2c_port = I2C_NUM_0,
        .sda = I2C_SDA,
        .scl = I2C_SCL,
        .reset = GPIO_NUM_NC
    };

    u8g2_esp32_hal_init(&hal);

    // Configuração SSD1306 128x64 I2C
    u8g2_Setup_ssd1306_i2c_128x64_noname_f(
        &u8g2,
        U8G2_R0,
        u8g2_esp32_i2c_cb,
        u8g2_esp32_delay_cb
    );

    u8g2_SetI2CAddress(&u8g2, 0x3C << 1);
    u8g2_InitDisplay(&u8g2);
    u8g2_SetPowerSave(&u8g2, 0);

    ESP_LOGI(TAG, "Display inicializado");

    /* Inicializa NVS (obrigatório antes de Wi-Fi) */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG2, "Inicializando Wi-Fi STA...");
    wifi_init_sta();

    u8g2_ClearBuffer(&u8g2);

    /*u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);*/
     u8g2_SetFont(&u8g2, u8g2_font_8x13B_tf);
    u8g2_DrawStr(&u8g2, 0, 12, "BITCOIN MONITOR");
    u8g2_DrawStr(&u8g2, 0, 28, "BTC-U$D PRICE:");
    u8g2_DrawStr(&u8g2, 0, 44, "Loading...");
            
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
    u8g2_DrawLine(&u8g2, 0, 55, 127, 55);
                    
    u8g2_SendBuffer(&u8g2);

    /* Task do LED heartbeat */
    xTaskCreate(heartbeat_task, "heartbeat_task", 2048, NULL, 5, NULL);

    /* Task do preço do Bitcoin e atualiza valor na tela LCD */
    xTaskCreate(btc_price_task, "btc_price_task", 4096, NULL, 5, NULL);

    /* app_main pode simplesmente “dormir” */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        
    }
}
