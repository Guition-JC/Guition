#include "monitor_json.h"
#ifndef MONITOR_COLLECTOR_HOST_TEST
#include "monitor_collector.h"
#else
#include "monitor_ui.h"
#endif
#ifndef MONITOR_COLLECTOR_HOST_TEST
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define GPUS 8
#define SENSORS 24
#define NICS 16
#define METRICS (2 + GPUS * 3 + SENSORS + NICS * 2)
#define HISTORY 31
#define BODY_LIMIT 32768

typedef struct {
  char id[128], name[128];
  bool active, fan;
} Identity;
typedef struct {
  double value;
  MonitorPoint points[HISTORY];
  uint64_t ticks[HISTORY];
  size_t count;
} Reading;
typedef struct {
  Reading readings[METRICS];
  Identity gpu[GPUS], sensor[SENSORS], nic[NICS];
  double received[NICS], sent[NICS];
  char hostname[128], updated[16], status[80];
  bool has_update;
  MonitorConnection connection;
  uint64_t sampled;
} Model;
#ifndef MONITOR_COLLECTOR_HOST_TEST
typedef struct {
  char url[384], user[128], pass[128];
  unsigned generation;
  bool paused;
} Config;
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static bool stopping;
static lv_timer_t *close_timer;
static Config settings;
static Model *current, *published, *shown;
static char *http_body;
static MjDocument *http_document;
static MonitorSnapshot snapshot;
static MonitorGpu gpu_view[GPUS];
static MonitorDevice device_view[GPUS + SENSORS + 1];
static MonitorInterface nic_view[NICS];
static MonitorMetric gpu_temp[GPUS], gpu_fan[GPUS], sensor_view[SENSORS];
static MonitorMetric cpu_temp[SENSORS], cpu_fan[SENSORS];
static unsigned serial, shown_serial;

#endif
static double number(MjDocument *d, int o, const char *key) {
  return mj_number(d, mj_get(d, o, key));
}
static void string(MjDocument *d, int o, const char *key, char *s, size_t n) {
  if (!mj_string(d, mj_get(d, o, key), s, n))
    s[0] = 0;
}
static void reset(Model *m) {
  memset(m, 0, sizeof(*m));
  for (int i = 0; i < METRICS; i++)
    m->readings[i].value = NAN;
  for (int i = 0; i < NICS; i++)
    m->received[i] = m->sent[i] = NAN;
  m->connection = MONITOR_CONNECTING;
  snprintf(m->status, sizeof(m->status), "Connecting");
}
static void connection_transition(Model *m, bool paused) {
  m->connection = paused ? MONITOR_OFFLINE : MONITOR_CONNECTING;
  snprintf(m->status, sizeof(m->status), "%s",
           paused ? "Wi-Fi unavailable" : "Connecting");
}
static void begin_sample(Model *m) {
  for (int i = 0; i < METRICS; i++)
    m->readings[i].value = NAN;
  for (int i = 0; i < GPUS; i++)
    m->gpu[i].active = false;
  for (int i = 0; i < SENSORS; i++)
    m->sensor[i].active = false;
  for (int i = 0; i < NICS; i++)
    m->nic[i].active = false;
}
static int slot(Identity *ids, int max, const char *id, const char *name) {
  if (!*id)
    return -1;
  int free_slot = -1;
  for (int i = 0; i < max; i++) {
    if (!strcmp(ids[i].id, id))
      return i;
    if (!*ids[i].id && free_slot < 0)
      free_slot = i;
  }
  if (free_slot >= 0) {
    snprintf(ids[free_slot].id, sizeof(ids[free_slot].id), "%s", id);
    snprintf(ids[free_slot].name, sizeof(ids[free_slot].name), "%s",
             *name ? name : id);
  }
  return free_slot;
}
static void history(Model *m, uint64_t now, bool success) {
  for (int i = 0; i < METRICS; i++) {
    Reading *r = &m->readings[i];
    size_t start = 0;
    while (start < r->count && now - r->ticks[start] > 60000)
      start++;
    if (start) {
      memmove(r->ticks, r->ticks + start,
              (r->count - start) * sizeof(*r->ticks));
      memmove(r->points, r->points + start,
              (r->count - start) * sizeof(*r->points));
      r->count -= start;
    }
    if (r->count == HISTORY) {
      memmove(r->ticks, r->ticks + 1, (HISTORY - 1) * sizeof(*r->ticks));
      memmove(r->points, r->points + 1, (HISTORY - 1) * sizeof(*r->points));
      r->count--;
    }
    r->ticks[r->count] = now;
    r->points[r->count++].value = success ? r->value : NAN;
    for (size_t j = 0; j < r->count; j++)
      r->points[j].age_ms = (uint32_t)(now - r->ticks[j]);
  }
}
#ifndef MONITOR_COLLECTOR_HOST_TEST
typedef struct {
  char *data;
  size_t used;
  bool overflow;
} Response;
static esp_err_t http_event(esp_http_client_event_t *e) {
  Response *r = e->user_data;
  if (e->event_id == HTTP_EVENT_ON_DATA) {
    if (e->data_len < 0 || (size_t)e->data_len > BODY_LIMIT - r->used) {
      r->overflow = true;
      return ESP_FAIL;
    }
    memcpy(r->data + r->used, e->data, e->data_len);
    r->used += e->data_len;
    r->data[r->used] = 0;
  }
  return ESP_OK;
}
static int fetch(const Config *c, const char *endpoint, char *body) {
  char url[448];
  if (snprintf(url, sizeof(url), "%s/%s", c->url, endpoint) >= (int)sizeof(url))
    return -1;
  Response response = {.data = body};
  body[0] = 0;
  esp_http_client_config_t hc = {.url = url,
                                 .timeout_ms = 3000,
                                 .event_handler = http_event,
                                 .user_data = &response,
                                 .disable_auto_redirect = true,
                                 .username = *c->user ? c->user : NULL,
                                 .password = *c->user ? c->pass : NULL,
                                 .auth_type = *c->user ? HTTP_AUTH_TYPE_BASIC
                                                       : HTTP_AUTH_TYPE_NONE,
                                 .crt_bundle_attach = esp_crt_bundle_attach};
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  if (!h)
    return -1;
  esp_err_t err = esp_http_client_perform(h);
  int status = esp_http_client_get_status_code(h);
  esp_http_client_cleanup(h);
  return err == ESP_OK && !response.overflow ? status : -1;
}
static bool object_response(const Config *c, const char *endpoint, char *body,
                            MjDocument *d, char kind, int *status) {
  xSemaphoreTake(lock, portMAX_DELAY);
  bool active = !stopping && !settings.paused && c->generation == settings.generation;
  xSemaphoreGive(lock);
  if (!active) {
    *status = -1;
    return false;
  }
  *status = fetch(c, endpoint, body);
  return *status == 200 && mj_parse(d, body) && d->tokens[0].type == kind;
}
#endif
static void parse_gpus(Model *m, MjDocument *d) {
  int p = 1;
  for (int j = 0; j < d->tokens[0].count; j++, p = d->tokens[p].next) {
    char id[128], name[128];
    string(d, p, "gpu_id", id, sizeof(id));
    string(d, p, "name", name, sizeof(name));
    int i = slot(m->gpu, GPUS, id, name);
    if (i < 0)
      continue;
    m->gpu[i].active = true;
    m->readings[2 + 3 * i].value = number(d, p, "proc");
    m->readings[3 + 3 * i].value = number(d, p, "temperature");
    /* Glances GPU fan_speed is a percentage, not RPM. */
    m->readings[4 + 3 * i].value = NAN;
  }
}
static void parse_sensors(Model *m, MjDocument *d) {
  int p = 1;
  for (int j = 0; j < d->tokens[0].count; j++, p = d->tokens[p].next) {
    char label[100], type[40], id[128];
    string(d, p, "label", label, sizeof(label));
    string(d, p, "type", type, sizeof(type));
    bool fan = !strcmp(type, "fan_speed");
    if (!fan && strncmp(type, "temperature", 11))
      continue;
    if (snprintf(id, sizeof(id), "%s:%s", type, label) >= (int)sizeof(id))
      continue;
    int i = slot(m->sensor, SENSORS, id, label);
    if (i < 0)
      continue;
    m->sensor[i].active = true;
    m->sensor[i].fan = fan;
    m->readings[2 + GPUS * 3 + i].value = number(d, p, "value");
  }
}
/* Glances also marks NVMe, wireless and GPU probes as temperature_core.
 * Only explicit CPU labels belong to the CPU overview; preserve other probes. */
static unsigned cpu_sensor_priority(const Identity *sensor) {
  const char *name = sensor->name;
  if (sensor->fan)
    return !strcasecmp(name, "cpu_fan") || !strcasecmp(name, "CPU Fan") ? 1 : 0;
  if (!strcasecmp(name, "Tctl"))
    return 1;
  if (!strcasecmp(name, "Tdie"))
    return 2;
  if (!strncasecmp(name, "Package id ", 11) &&
      name[11] && strspn(name + 11, "0123456789") == strlen(name + 11))
    return 3;
  if (!strcasecmp(name, "CPU") || !strcasecmp(name, "CPU Temp") ||
      !strcasecmp(name, "CPU Temperature"))
    return 4;
  if ((!strncasecmp(name, "Core ", 5) && name[5] &&
       strspn(name + 5, "0123456789") == strlen(name + 5)) ||
      !strcasecmp(name, "Core (mean)"))
    return 5;
  if (!strncasecmp(name, "Tccd", 4) && name[4] &&
      strspn(name + 4, "0123456789") == strlen(name + 4))
    return 6;
  return 0;
}
static double rate(MjDocument *d, int p, const char *key, const char *delta) {
  double v = number(d, p, key);
  if (isnan(v)) {
    double t = number(d, p, "time_since_update");
    if (t > 0)
      v = number(d, p, delta) / t;
  }
  return v;
}
static void parse_network(Model *m, MjDocument *d) {
  int p = 1;
  for (int j = 0; j < d->tokens[0].count; j++, p = d->tokens[p].next) {
    char id[128];
    string(d, p, "interface_name", id, sizeof(id));
    int i = slot(m->nic, NICS, id, id);
    if (i < 0)
      continue;
    m->nic[i].active = !mj_false(d, mj_get(d, p, "is_up"));
    int k = 2 + GPUS * 3 + SENSORS + i * 2;
    m->readings[k].value = rate(d, p, "bytes_recv_rate_per_sec", "bytes_recv");
    m->readings[k + 1].value =
        rate(d, p, "bytes_sent_rate_per_sec", "bytes_sent");
    m->received[i] = number(d, p, "bytes_recv_gauge");
    m->sent[i] = number(d, p, "bytes_sent_gauge");
  }
}
#ifndef MONITOR_COLLECTOR_HOST_TEST
static void task(void *unused) {
  (void)unused;
  Config c;
  unsigned generation = 0;
  unsigned failures = 0;
  char *body = http_body;
  MjDocument *doc = http_document;
  for (;;) {
    xSemaphoreTake(lock, portMAX_DELAY);
    if (stopping) {
      memset(&c, 0, sizeof(c));
      worker = NULL;
      xSemaphoreGive(lock);
      vTaskDelete(NULL);
      return;
    }
    c = settings;
    xSemaphoreGive(lock);
    if (c.generation != generation) {
      reset(current);
      generation = c.generation;
      failures = 0;
    }
    if (c.paused || !*c.url) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
      continue;
    }
    int status = 0;
    bool success = object_response(&c, "cpu", body, doc, '{', &status);
    if (success) {
      begin_sample(current);
      current->readings[0].value = number(doc, 0, "total");
      if (object_response(&c, "mem", body, doc, '{', &status))
        current->readings[1].value = number(doc, 0, "percent");
      if (object_response(&c, "gpu", body, doc, '[', &status))
        parse_gpus(current, doc);
      if (object_response(&c, "sensors", body, doc, '[', &status))
        parse_sensors(current, doc);
      if (object_response(&c, "network", body, doc, '[', &status))
        parse_network(current, doc);
      if (!*current->hostname &&
          object_response(&c, "system", body, doc, '{', &status))
        string(doc, 0, "hostname", current->hostname,
               sizeof(current->hostname));
      current->connection = MONITOR_ONLINE;
      current->has_update = true;
      current->updated[0] = 0;
      if (object_response(&c, "now", body, doc, '{', &status)) {
        char iso[80];
        string(doc, 0, "iso", iso, sizeof(iso));
        if (strlen(iso) >= 19 && iso[10] == 'T' && iso[13] == ':' &&
            iso[16] == ':') {
          memcpy(current->updated, iso + 11, 8);
          current->updated[8] = 0;
        }
      }
      if (!*current->updated) {
        time_t wall = time(NULL);
        if (wall > 1700000000) {
          struct tm local;
          localtime_r(&wall, &local);
          strftime(current->updated, sizeof(current->updated), "%H:%M:%S",
                   &local);
        }
      }
      snprintf(current->status, sizeof(current->status), "Online");
      failures = 0;
    } else {
      current->connection = MONITOR_OFFLINE;
      snprintf(current->status, sizeof(current->status), "%s",
               status == 401 || status == 403 ? "Authentication failed"
               : status == 200                ? "Invalid server response"
               : status < 0 ? "Connection failed or response too large"
                            : "HTTP request failed");
      if (failures < 4)
        failures++;
    }
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000);
    if (success && current->sampled && now - current->sampled > 4000)
      history(current, now - 1, false);
    history(current, now, success);
    current->sampled = now;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (settings.generation == generation && !settings.paused && !stopping) {
      memcpy(published, current, sizeof(*published));
      serial++;
    }
    xSemaphoreGive(lock);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000u << failures));
  }
}
static MonitorMetric metric(int index, const char *label) {
  Reading *r = &shown->readings[index];
  return (MonitorMetric){
      .label = label, .value = r->value, .history = {r->points, r->count}};
}
void monitor_collector_release(void) {
  if (close_timer) {
    lv_timer_delete(close_timer);
    close_timer = NULL;
  }
  free(current);
  free(published);
  free(shown);
  free(http_body);
  free(http_document);
  current = NULL;
  published = NULL;
  shown = NULL;
  http_body = NULL;
  http_document = NULL;
  memset(&settings, 0, sizeof(settings));
  if (lock) {
    vSemaphoreDelete(lock);
    lock = NULL;
  }
}

bool monitor_collector_prepare_close(void) {
  if (!lock)
    return true;
  if (xSemaphoreTake(lock, 0) != pdTRUE)
    return false;
  stopping = true;
  bool ready = worker == NULL;
  if (!ready)
    xTaskNotifyGive(worker);
  xSemaphoreGive(lock);
  return ready;
}

static void poll_close(lv_timer_t *timer) {
  (void)timer;
  if (monitor_collector_prepare_close())
    monitor_collector_release();
}

void monitor_collector_close_deferred(void) {
  if (!close_timer)
    return;
  if (monitor_collector_prepare_close()) {
    monitor_collector_release();
    return;
  }
  lv_timer_resume(close_timer);
  lv_timer_reset(close_timer);
}

esp_err_t monitor_collector_start(void) {
  if (lock)
    return ESP_ERR_INVALID_STATE;
  const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  current = heap_caps_malloc(sizeof(*current), caps);
  published = heap_caps_malloc(sizeof(*published), caps);
  shown = heap_caps_malloc(sizeof(*shown), caps);
  http_body = heap_caps_malloc(BODY_LIMIT + 1, caps);
  http_document = heap_caps_malloc(sizeof(*http_document), caps);
  lock = xSemaphoreCreateMutex();
  close_timer = lv_timer_create(poll_close, 50, NULL);
  if (!current || !published || !shown || !http_body || !http_document ||
      !lock || !close_timer) {
    monitor_collector_release();
    return ESP_ERR_NO_MEM;
  }
  lv_timer_pause(close_timer);
  reset(current);
  reset(published);
  serial = 1;
  shown_serial = 0;
  settings.paused = true;
  stopping = false;
  if (xTaskCreate(task, "glances", 8192, NULL, 4, &worker) != pdPASS) {
    monitor_collector_release();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
esp_err_t monitor_collector_configure(const char *url, const char *user,
                                      const char *pass) {
  if (!lock)
    return ESP_ERR_INVALID_STATE;
  if (!url || !*url)
    return ESP_ERR_INVALID_ARG;
  if (!user)
    user = "";
  if (!pass)
    pass = "";
  if (strlen(url) >= sizeof(settings.url) ||
      strlen(user) >= sizeof(settings.user) ||
      strlen(pass) >= sizeof(settings.pass) ||
      (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)))
    return ESP_ERR_INVALID_ARG;
  xSemaphoreTake(lock, portMAX_DELAY);
  snprintf(settings.url, sizeof(settings.url), "%s", url);
  size_t n = strlen(settings.url);
  while (n && settings.url[n - 1] == '/')
    settings.url[--n] = 0;
  snprintf(settings.user, sizeof(settings.user), "%s", user);
  snprintf(settings.pass, sizeof(settings.pass), "%s", pass);
  settings.generation++;
  settings.paused = false;
  reset(published);
  serial++;
  xSemaphoreGive(lock);
  xTaskNotifyGive(worker);
  return ESP_OK;
}
void monitor_collector_pause(bool paused) {
  if (!lock)
    return;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool changed = settings.paused != paused;
  settings.paused = paused;
  if (changed && *settings.url) {
    connection_transition(published, paused);
    serial++;
  }
  xSemaphoreGive(lock);
  if (changed)
    xTaskNotifyGive(worker);
}
void monitor_collector_status(char *text, size_t capacity) {
  if (!text || !capacity)
    return;
  text[0] = 0;
  if (!lock)
    return;
  xSemaphoreTake(lock, portMAX_DELAY);
  snprintf(text, capacity, "%s", published->status);
  xSemaphoreGive(lock);
}
const MonitorSnapshot *monitor_collector_snapshot(bool force) {
  if (!lock)
    return NULL;
  xSemaphoreTake(lock, portMAX_DELAY);
  if (!force && serial == shown_serial) {
    xSemaphoreGive(lock);
    return NULL;
  }
  memcpy(shown, published, sizeof(*shown));
  shown_serial = serial;
  xSemaphoreGive(lock);
  snapshot = (MonitorSnapshot){
      .hostname = *shown->hostname ? shown->hostname : "Glances",
      .connection = shown->connection,
      .updated_at =
          shown->has_update && *shown->updated ? shown->updated : NULL,
      .cpu = metric(0, "CPU"),
      .memory = metric(1, "Memory"),
      .gpus = gpu_view,
      .devices = device_view,
      .interfaces = nic_view};
  MonitorDevice cpu = {.id = "cpu", .name = "CPU",
                       .temperatures = cpu_temp, .fans = cpu_fan};
  unsigned best_temp = 0, best_fan = 0;
  for (int i = 0; i < SENSORS; i++) {
    Identity *s = &shown->sensor[i];
    unsigned priority = cpu_sensor_priority(s);
    if (!*s->id || !priority)
      continue;
    MonitorMetric value = metric(2 + GPUS * 3 + i, s->name);
    MonitorMetric *values = s->fan ? cpu_fan : cpu_temp;
    size_t *count = s->fan ? &cpu.fan_count : &cpu.temperature_count;
    unsigned *best = s->fan ? &best_fan : &best_temp;
    /* Prefer an available package/control reading, independent of API order. */
    unsigned rank = priority + (isfinite(value.value) ? 0 : 100);
    size_t index = (*count)++;
    if (!index || rank < *best) {
      if (index)
        values[index] = values[0];
      values[0] = value;
      *best = rank;
    } else {
      values[index] = value;
    }
  }
  if (cpu.temperature_count || cpu.fan_count)
    device_view[snapshot.device_count++] = cpu;
  for (int i = 0; i < GPUS; i++)
    if (*shown->gpu[i].id) {
      Identity *g = &shown->gpu[i];
      gpu_view[snapshot.gpu_count++] =
          (MonitorGpu){.id = g->id,
                       .name = g->name,
                       .load = metric(2 + i * 3, "GPU"),
                       .frequency = false};
      gpu_temp[i] = metric(3 + i * 3, "Temperature");
      gpu_fan[i] = metric(4 + i * 3, "Fan");
      device_view[snapshot.device_count++] =
          (MonitorDevice){.id = g->id,
                          .name = g->name,
                          .gpu_id = g->id,
                          .temperatures = &gpu_temp[i],
                          .temperature_count = 1,
                          .fans = &gpu_fan[i],
                          .fan_count = 1};
    }
  for (int i = 0; i < SENSORS; i++)
    if (*shown->sensor[i].id && !cpu_sensor_priority(&shown->sensor[i])) {
      Identity *s = &shown->sensor[i];
      sensor_view[i] = metric(2 + GPUS * 3 + i, s->name);
      device_view[snapshot.device_count++] =
          (MonitorDevice){.id = s->id,
                          .name = s->name,
                          .temperatures = s->fan ? NULL : &sensor_view[i],
                          .temperature_count = s->fan ? 0 : 1,
                          .fans = s->fan ? &sensor_view[i] : NULL,
                          .fan_count = s->fan ? 1 : 0};
    }
  for (int i = 0; i < NICS; i++)
    if (*shown->nic[i].id) {
      Identity *n = &shown->nic[i];
      int k = 2 + GPUS * 3 + SENSORS + i * 2;
      nic_view[snapshot.interface_count++] =
          (MonitorInterface){.id = n->id,
                             .name = n->name,
                             .available = n->active,
                             .receive = metric(k, "Receive"),
                             .send = metric(k + 1, "Send"),
                             .total_receive = shown->received[i],
                             .total_send = shown->sent[i]};
    }
  return &snapshot;
}

bool monitor_collector_present(MonitorUi *ui) {
  const MonitorSnapshot *latest = ui ? monitor_collector_snapshot(false) : NULL;
  if (!latest) return false;
  monitor_ui_set_snapshot(ui, latest);
  return true;
}

bool monitor_collector_present_force(MonitorUi *ui) {
  const MonitorSnapshot *latest = ui ? monitor_collector_snapshot(true) : NULL;
  if (!latest) return false;
  monitor_ui_set_snapshot(ui, latest);
  return true;
}

#endif
