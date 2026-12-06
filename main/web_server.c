#include "web_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "doom_esp32.h"

static const char *TAG = "web_server";

#define MAX_WS_CLIENTS 4
#define WS_STREAM_HZ   30
#define WS_STREAM_MS   (1000 / WS_STREAM_HZ)

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[]   asm("_binary_index_html_end");

static httpd_handle_t s_httpd = NULL;
static SemaphoreHandle_t s_work_done = NULL;
static uint8_t *s_ws_frame_buf = NULL;
static volatile int s_ws_client_count = 0;
static int s_pending_close_fds[MAX_WS_CLIENTS];
static int s_pending_close_cnt = 0;
static portMUX_TYPE s_ip_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_sta_ip[16] = "";
static esp_timer_handle_t s_sta_retry_timer = NULL;

int web_server_client_count(void)
{
    return s_ws_client_count;
}

bool web_server_get_sta_ip(char *out_ip, size_t out_len)
{
    if (!out_ip || out_len == 0) return false;
    portENTER_CRITICAL(&s_ip_mux);
    snprintf(out_ip, out_len, "%s", s_sta_ip);
    portEXIT_CRITICAL(&s_ip_mux);
    return out_ip[0] != '\0';
}

static esp_err_t index_get_handler(httpd_req_t *req)
{
    size_t len = (size_t)(index_html_end - index_html_start);
    if (len > 0 && index_html_start[len - 1] == '\0') {
        len--;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_html_start, (ssize_t)len);
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        return ret;
    }

    if (ws_pkt.type == HTTPD_WS_TYPE_CLOSE) {
        doom_esp_set_web_mask(0);
        return ESP_OK;
    }

    if (ws_pkt.len > 0 && ws_pkt.len < 64) {
        uint8_t buf[64];
        ws_pkt.payload = buf;
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        if (ret != ESP_OK) {
            return ret;
        }
        buf[ws_pkt.len] = '\0';

        if (buf[0] == 'K' && buf[1] == ':') {
            unsigned long mask = strtoul((const char *)&buf[2], NULL, 10);
            doom_esp_set_web_mask((uint32_t)mask);
        } else if (buf[0] == 'W' && buf[1] == ':' && buf[2] >= '1' && buf[2] <= '7') {
            doom_esp_send_raw_key(true, buf[2]);
            doom_esp_send_raw_key(false, buf[2]);
        }
    } else if (ws_pkt.len >= 64) {
        uint8_t *tmp = malloc(ws_pkt.len + 1);
        if (tmp) {
            ws_pkt.payload = tmp;
            httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
            free(tmp);
        }
    }

    return ESP_OK;
}

static void ws_close_cb(httpd_handle_t hd, int sockfd)
{
    (void)hd;
    doom_esp_set_web_mask(0);
    close(sockfd);
}

static void tune_ws_socket(int fd)
{
    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    struct timeval snd_to = { .tv_sec = 0, .tv_usec = 60000 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &snd_to, sizeof(snd_to));
}

static void queue_close_fd(int fd)
{
    for (int i = 0; i < s_pending_close_cnt; i++) {
        if (s_pending_close_fds[i] == fd) return;
    }
    if (s_pending_close_cnt < MAX_WS_CLIENTS) {
        s_pending_close_fds[s_pending_close_cnt++] = fd;
    }
}
static bool ws_fd_writable(int fd)
{
    struct pollfd pfd = {
        .fd = fd,
        .events = POLLOUT,
        .revents = 0,
    };
    return poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLOUT);
}

static bool send_all_sock(httpd_handle_t hd, int fd, const uint8_t *buf, size_t len)
{
    int64_t deadline = esp_timer_get_time() + 100000LL;
    size_t sent = 0;
    while (sent < len) {
        int n = httpd_socket_send(hd, fd, (const char *)(buf + sent), len - sent, 0);
        if (n <= 0) {
            return false;
        }
        sent += (size_t)n;
        if (sent < len && esp_timer_get_time() > deadline) {
            return false;
        }
    }
    return true;
}

static bool send_ws_binary_safe(httpd_handle_t hd, int fd, const uint8_t *payload, size_t len)
{
    uint8_t hdr[4];
    hdr[0] = 0x82; /* FIN + binary frame */
    hdr[1] = 126;  /* 16-bit extended length (DOOM_ASCII_BYTES = 16000) */
    hdr[2] = (uint8_t)((len >> 8) & 0xFF);
    hdr[3] = (uint8_t)(len & 0xFF);

    if (!send_all_sock(hd, fd, hdr, sizeof(hdr))) {
        return false;
    }
    return send_all_sock(hd, fd, payload, len);
}

static void ws_broadcast_work(void *arg)
{
    (void)arg;
    static uint32_t last_seq = 0;
    static int prev_ws_cnt = 0;
    static int idle_ticks = 0;
    static int tracked_fds[MAX_WS_CLIENTS] = { -1, -1, -1, -1 };
    static uint8_t stall_ticks[MAX_WS_CLIENTS] = { 0 };

    if (!s_httpd || !s_ws_frame_buf) {
        if (s_work_done) xSemaphoreGive(s_work_done);
        return;
    }

    int client_fds[7];
    size_t fds_count = sizeof(client_fds) / sizeof(client_fds[0]);
    if (httpd_get_client_list(s_httpd, &fds_count, client_fds) != ESP_OK) {
        s_ws_client_count = 0;
        if (s_work_done) xSemaphoreGive(s_work_done);
        return;
    }

    int ws_fds[MAX_WS_CLIENTS];
    int ws_cnt = 0;
    for (size_t i = 0; i < fds_count && ws_cnt < MAX_WS_CLIENTS; i++) {
        int fd = client_fds[i];
        if (httpd_ws_get_fd_info(s_httpd, fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
            ws_fds[ws_cnt++] = fd;
        }
    }
    s_ws_client_count = ws_cnt;

    if (ws_cnt > 0) {
        uint32_t seq = doom_esp_get_frame(s_ws_frame_buf);
        bool force = (ws_cnt != prev_ws_cnt) || (++idle_ticks >= 15);
        if (seq > 0 && (seq != last_seq || force)) {
            last_seq = seq;
            idle_ticks = 0;

            for (int i = 0; i < ws_cnt; i++) {
                int fd = ws_fds[i];
                int slot = -1;
                for (int s = 0; s < MAX_WS_CLIENTS; s++) {
                    if (tracked_fds[s] == fd) {
                        slot = s;
                        break;
                    }
                }
                if (slot < 0) {
                    tune_ws_socket(fd);
                    for (int s = 0; s < MAX_WS_CLIENTS; s++) {
                        bool still_open = false;
                        for (int k = 0; k < ws_cnt; k++) {
                            if (tracked_fds[s] == ws_fds[k]) still_open = true;
                        }
                        if (!still_open) {
                            tracked_fds[s] = fd;
                            stall_ticks[s] = 0;
                            slot = s;
                            break;
                        }
                    }
                }

                if (!ws_fd_writable(fd)) {
                    if (slot >= 0 && ++stall_ticks[slot] >= 30) {
                        stall_ticks[slot] = 0;
                        tracked_fds[slot] = -1;
                        queue_close_fd(fd);
                    }
                    continue;
                }

                if (slot >= 0) stall_ticks[slot] = 0;
                if (!send_ws_binary_safe(s_httpd, fd, s_ws_frame_buf, DOOM_ASCII_BYTES)) {
                    if (slot >= 0) {
                        tracked_fds[slot] = -1;
                        stall_ticks[slot] = 0;
                    }
                    queue_close_fd(fd);
                }
            }
        }
    } else {
        idle_ticks = 0;
    }
    prev_ws_cnt = ws_cnt;

    if (s_work_done) xSemaphoreGive(s_work_done);
}

static void ws_stream_task(void *arg)
{
    (void)arg;
    s_ws_frame_buf = heap_caps_malloc(DOOM_ASCII_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_ws_frame_buf) {
        ESP_LOGE(TAG, "Failed to allocate WS frame buffer");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "WS stream task started on Core %d", xPortGetCoreID());
    TickType_t last_wake = xTaskGetTickCount();

    while (1) {
        TickType_t now = xTaskGetTickCount();
        if ((now - last_wake) > pdMS_TO_TICKS(WS_STREAM_MS * 2)) {
            last_wake = now;
        }
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(WS_STREAM_MS));
        if (!s_httpd || !s_work_done) continue;

        if (httpd_queue_work(s_httpd, ws_broadcast_work, NULL) == ESP_OK) {
            if (xSemaphoreTake(s_work_done, pdMS_TO_TICKS(500)) == pdTRUE && s_pending_close_cnt > 0) {
                /* Wait briefly so httpd finishes returning from ctrl_msg & frees ctrl_sock_semaphore */
                vTaskDelay(pdMS_TO_TICKS(2));
                for (int i = 0; i < s_pending_close_cnt; i++) {
                    httpd_sess_trigger_close(s_httpd, s_pending_close_fds[i]);
                }
                s_pending_close_cnt = 0;
            }
        }
    }
}

static void sta_retry_cb(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        if (DOOM_STA_SSID[0] != '\0') {
            ESP_LOGI(TAG, "STA connecting to '%s'...", DOOM_STA_SSID);
            esp_wifi_connect();
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        portENTER_CRITICAL(&s_ip_mux);
        s_sta_ip[0] = '\0';
        portEXIT_CRITICAL(&s_ip_mux);
        if (s_sta_retry_timer) {
            esp_timer_stop(s_sta_retry_timer);
            esp_timer_start_once(s_sta_retry_timer, 5000000ULL);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        char ipbuf[16];
        esp_ip4addr_ntoa(&event->ip_info.ip, ipbuf, sizeof(ipbuf));
        portENTER_CRITICAL(&s_ip_mux);
        snprintf(s_sta_ip, sizeof(s_sta_ip), "%s", ipbuf);
        portEXIT_CRITICAL(&s_ip_mux);
        ESP_LOGI(TAG, "STA connected to '%s'! Open http://%s/", DOOM_STA_SSID, ipbuf);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_LOST_IP) {
        portENTER_CRITICAL(&s_ip_mux);
        s_sta_ip[0] = '\0';
        portEXIT_CRITICAL(&s_ip_mux);
    }
}

static esp_err_t start_softap(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    if (!ap_netif || !sta_netif) {
        return ESP_FAIL;
    }

    esp_netif_ip_info_t ip_info;
    memset(&ip_info, 0, sizeof(ip_info));
    ip_info.ip.addr = inet_addr("192.168.4.1");
    ip_info.gw.addr = inet_addr("192.168.4.1");
    ip_info.netmask.addr = inet_addr("255.255.255.0");

    ESP_ERROR_CHECK(esp_netif_dhcps_stop(ap_netif));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap_netif, &ip_info));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(ap_netif));

    const esp_timer_create_args_t timer_args = {
        .callback = sta_retry_cb,
        .name = "sta_retry",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_sta_retry_timer));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap_config = {
        .ap = {
            .ssid = DOOM_WIFI_SSID,
            .ssid_len = (uint8_t)strlen(DOOM_WIFI_SSID),
            .channel = DOOM_WIFI_CHANNEL,
            .password = DOOM_WIFI_PASS,
            .max_connection = DOOM_WIFI_MAX_CONN,
            .authmode = WIFI_AUTH_OPEN,
            .pmf_cfg = {
                .required = false,
            },
        },
    };

    bool use_sta = (DOOM_STA_SSID[0] != '\0');
    ESP_ERROR_CHECK(esp_wifi_set_mode(use_sta ? WIFI_MODE_APSTA : WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    if (use_sta) {
        wifi_config_t sta_config = {
            .sta = {
                .ssid = DOOM_STA_SSID,
                .password = DOOM_STA_PASS,
                .threshold.authmode = WIFI_AUTH_WPA2_PSK,
                .pmf_cfg = {
                    .capable = true,
                    .required = false,
                },
            },
        };
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_LOGI(TAG, "Wi-Fi ready: AP='%s' (192.168.4.1)%s%s",
             DOOM_WIFI_SSID, use_sta ? ", STA=" : "", use_sta ? DOOM_STA_SSID : "");
    return ESP_OK;
}

static esp_err_t start_http_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;
    config.max_open_sockets = 7;
    config.backlog_conn = 8;
    config.lru_purge_enable = true;
    config.close_fn = ws_close_cb;

    ESP_ERROR_CHECK(httpd_start(&s_httpd, &config));

    static const httpd_uri_t uri_root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_get_handler,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &uri_root));

    static const httpd_uri_t uri_ws = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = ws_handler,
        .user_ctx = NULL,
        .is_websocket = true,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &uri_ws));

    ESP_LOGI(TAG, "HTTP/WS server listening on http://192.168.4.1/");
    return ESP_OK;
}

esp_err_t web_server_start(void)
{
    s_work_done = xSemaphoreCreateBinary();
    if (!s_work_done) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(start_softap());
    ESP_ERROR_CHECK(start_http_server());

    BaseType_t ok = xTaskCreatePinnedToCore(
        ws_stream_task,
        "ws_stream",
        4096,
        NULL,
        5,
        NULL,
        0
    );
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
