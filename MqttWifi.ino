#include "Arduino.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <WiFiManager.h>
#include <Preferences.h>
#include "MqttWifi.h"
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include "credentials.h"

// *************************************************************************************************************
// 
// konfiguration, wifi und mqtt verbindung
// 
// die zugangsdaten werden im konfigurationsportal (WiFiManager) eingegeben und im flash gespeichert, nicht im source code
// 
// *************************************************************************************************************

/*
die ip bekommt man im Mosquitto heraus ueber 

  tail -f /var/log/mosquitto/mosquitto.log

  New client connected from 192.168.2.93:55814 as EBF2C66 (p2, c1, k60, u'MC161').
  New connection from 192.168.2.93:52887 on port 1883.
  
17  
*/
WiFiClient espClient;
PubSubClient MQTTclient(espClient);

// uebernimmt einen wert aus dem portal und schreibt ihn nur dann ins flash, wenn er sich geaendert hat 
void updateSetting(const char *key, char *buffer, size_t size, const char *newValue)
{
  if (strcmp(buffer, newValue) == 0) return; 
  strlcpy(buffer, newValue, size);
  prefs.putString(key, buffer);
  Serial.printf("Setting %s saved\n", key);
}

// wird beim speichern im portal aufgerufen. wurden nur mqtt daten geaendert (wifi felder leer), bliebe das portal sonst 
// bis zum timeout offen. ohne gespeichertes wifi bleibt es offen, da dann noch zugangsdaten fehlen 
void closePortalIfWifiUnchanged(void)
{
  if (wm.server->arg("s") == "" && wm.server->arg("p") == "" && wm.getWiFiIsSaved()) wm.stopConfigPortal();
}

// *************************************************************************************************************
// 
// konfiguration laden und mit wifi verbinden 
// 
// forcePortal = true (taster beim reset gehalten): das portal startet sofort, auch wenn das wifi erreichbar ist. 
// sonst startet es nur ohne wifi verbindung, und zwar nach einem reset / power on oder wenn noch gar kein wifi 
// gespeichert ist. 
// beim aufwachen aus dem deep sleep wuerde es bei einem ausfall des routers nur die batterie leeren. 
// 
// *************************************************************************************************************
bool setUpWifiData(esp_sleep_wakeup_cause_t wakeupCause, bool forcePortal)
{
    /* ---------   defaults -------- */    
    strcpy(deviceName,"ESP32-Wifi-Switch");
    strcpy(mqttHost,"192.168.4.10");
    strcpy(mqttPort,"1883");
    strcpy(mqttUser,"mqtt_user_change_me");
    strcpy(mqttPass,"mqtt_pass_change_me");
    strcpy(mqttClient,"mqtt_client_id_change_me");
    strcpy(mqttTopicRoot,"<siteId>/<client>");

    CreateClientName(deviceName, sizeof(deviceName));
    
    /* ---------- Gespeicherte Werte laden ---------- */
    prefs.begin("config", true);  // true = read-only mode
    prefs.getString("device", deviceName, sizeof(deviceName));
    prefs.getString("m_host", mqttHost, sizeof(mqttHost));
    prefs.getString("m_port", mqttPort, sizeof(mqttPort));
    prefs.getString("m_user", mqttUser, sizeof(mqttUser));
    prefs.getString("m_pass", mqttPass, sizeof(mqttPass));
    prefs.getString("m_id",   mqttClient, sizeof(mqttClient));
    prefs.getString("m_top",  mqttTopicRoot, sizeof(mqttTopicRoot));
    prefs.end();

    // static: wm merkt sich nur die adressen, und nach einem light sleep wird diese funktion erneut aufgerufen 
    static WiFiManagerParameter p_device("device", "Device name", deviceName, sizeof(deviceName) - 1);
    static WiFiManagerParameter p_mqtt_host("m_host", "MQTT Broker", mqttHost, sizeof(mqttHost) - 1);
    static WiFiManagerParameter p_mqtt_port("m_port", "MQTT Port", mqttPort, sizeof(mqttPort) - 1);
    static WiFiManagerParameter p_mqtt_user("m_user", "MQTT User", mqttUser, sizeof(mqttUser) - 1);
    static WiFiManagerParameter p_mqtt_pass("m_pass", "MQTT Password", mqttPass, sizeof(mqttPass) - 1);
    static WiFiManagerParameter p_mqtt_id  ("m_id",   "MQTT Client ID", mqttClient, sizeof(mqttClient) - 1);
    static WiFiManagerParameter p_mqtt_top ("m_top",  "MQTT Topic root", mqttTopicRoot, sizeof(mqttTopicRoot) - 1);

    static bool parametersAdded = false; 
    if (!parametersAdded)
    {
        wm.addParameter(&p_device);
        wm.addParameter(&p_mqtt_host);
        wm.addParameter(&p_mqtt_port);
        wm.addParameter(&p_mqtt_user);
        wm.addParameter(&p_mqtt_pass);
        wm.addParameter(&p_mqtt_id);
        wm.addParameter(&p_mqtt_top);
        parametersAdded = true; 
    }

    wm.setConnectTimeout(WIFI_CONNECT_TIMEOUT_s);
    wm.setConnectRetries(WIFI_CONNECT_RETRIES);
    wm.setConfigPortalTimeout(WIFI_PORTAL_TIMEOUT_s);

    // WiFiManager schaltet das nach dem speichern im portal ab. ohne persistent wird beim naechsten einschalten
    // des wifi (light sleep) das gespeicherte netz nicht gefunden 
    WiFi.persistent(true);

    wm.setSaveParamsCallback(closePortalIfWifiUnchanged);

    WifiConnected = false; 
    if (forcePortal)
    {
        Serial.println("Button held during reset, starting config portal");
        WiFi.mode(WIFI_STA);
        WifiConnected = wm.startConfigPortal(ACCESS_POINT_SSID, ACCESS_POINT_PASS);
    }

    // erst nur mit den gespeicherten zugangsdaten verbinden, ohne portal 
    wm.setEnableConfigPortal(false);
    if (!WifiConnected) WifiConnected = wm.autoConnect(ACCESS_POINT_SSID, ACCESS_POINT_PASS);

    if (!WifiConnected)
    {
        bool coldBoot = (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED);
        bool isRetry  = (wakeupCause == ESP_SLEEP_WAKEUP_TIMER);

        if (!forcePortal && (coldBoot || (!isRetry && !wm.getWiFiIsSaved())))
        {
            Serial.println("WiFi not connected, starting config portal");
            WifiConnected = wm.startConfigPortal(ACCESS_POINT_SSID, ACCESS_POINT_PASS);
        }
    }

    /* ---------- Werte aus Portal uebernehmen und nur bei aenderung speichern ---------- */
    prefs.begin("config", false);   // false = read/ write mode
    updateSetting("device", deviceName,    sizeof(deviceName),    p_device.getValue());
    updateSetting("m_host", mqttHost,      sizeof(mqttHost),      p_mqtt_host.getValue());
    updateSetting("m_port", mqttPort,      sizeof(mqttPort),      p_mqtt_port.getValue());
    updateSetting("m_user", mqttUser,      sizeof(mqttUser),      p_mqtt_user.getValue());
    updateSetting("m_pass", mqttPass,      sizeof(mqttPass),      p_mqtt_pass.getValue());
    updateSetting("m_id",   mqttClient,    sizeof(mqttClient),    p_mqtt_id.getValue());
    updateSetting("m_top",  mqttTopicRoot, sizeof(mqttTopicRoot), p_mqtt_top.getValue());
    prefs.end();

    // der "Device name" ist die mqtt client id. das portalfeld "MQTT Client ID" wird zur zeit nicht benutzt 
    ClientId = (String) deviceName;

    /* ---------- Debug ---------- */
    Serial.println("=== Konfiguration ===");
    Serial.printf("Device name: "); Serial.println(deviceName);
    Serial.printf("Device IP: "); Serial.println(WiFi.localIP());
    Serial.printf("RSSI: "); Serial.println(WiFi.RSSI());
    Serial.printf("MQTT host: "); Serial.println(mqttHost);
    Serial.printf("MQTT port: "); Serial.println(mqttPort);
    Serial.printf("MQTT user: "); Serial.println(mqttUser);
    Serial.printf("MQTT password: "); Serial.println(strlen(mqttPass) > 0 ? "***" : "(empty)");
    Serial.printf("MQTT client: "); Serial.println(mqttClient);
    Serial.printf("MQTT root topic: "); Serial.println(mqttTopicRoot);

    return WifiConnected;
}

// erzeugt aus der mac adresse einen eindeutigen namen, z.b. E123456. er ist der vorschlag fuer "Device name" im portal 
void CreateClientName(char *buffer, size_t size)
{
  char idStr[8];  // E + 6 Zeichen + Nullterminator
  uint64_t mac = ESP.getEfuseMac();
  
  // die oberen und unteren 32 Bit des 64 Bit Wertes mac werden XOR verknuepft, um eine eindeutige chip-id zu bekommen
  uint32_t chipId = (uint32_t)(mac >> 32) ^ (uint32_t)mac;
  if (sizeof(idStr) > size)
  {
    snprintf(buffer, size, "E%06X", chipId & 0xFFFFFF);
  }
  else
  {
    snprintf(buffer, sizeof(idStr), "E%06X", chipId & 0xFFFFFF);
  }
  return;
}

// stellt server, callback und timeouts ein, verbindet aber noch nicht. ein ungueltiger port wird durch 1883 ersetzt 
void initMQTT(void)
{
  int portvalue; 
  if (WifiConnected)
  {
    if (parseInt(mqttPort, &portvalue)) {
        MQTTclient.setServer(mqttHost, portvalue);
    } else {
        MQTTclient.setServer(mqttHost, 1883);
    }    
    MQTTclient.setCallback(MqttCallback);
    MQTTclient.setKeepAlive(60);
    MQTTclient.setSocketTimeout(MQTT_SOCKET_TIMEOUT_s);
    MQTTclient.setBufferSize(MQTT_BUFFER_SIZE);
    MqttReconnectCounter=0; 
  }
}

// *************************************************************************************************************
// 
// mit dem mqtt server verbinden
// 
// macht hoechstens MQTT_MAX_CONNECTION_ATTEMPTS versuche und startet das board nicht neu. klappt es nicht, geht 
// das board schlafen und versucht es spaeter noch einmal, siehe handleSleepMode() 
// 
// *************************************************************************************************************
bool reconnectMQTTClient(void) 
{
  if (!WifiConnected) return false; 

  for (int attempt = 1; attempt <= MQTT_MAX_CONNECTION_ATTEMPTS; attempt++)
  {
    if (MQTTclient.connected()) return true; 

    // ohne bestehende WiFi verbindung ist jeder versuch zwecklos
    if (WiFi.status() != WL_CONNECTED) 
    {
      Serial.println("WiFi connection lost, no MQTT connection possible");
      return false; 
    }

    Serial.printf("Attempting MQTT connection, attempt %d of %d\n", attempt, MQTT_MAX_CONNECTION_ATTEMPTS);
    MqttReconnectCounter++; 
    if (MQTTclient.connect(ClientId.c_str(), mqttUser, mqttPass)) 
    {
      Serial.println("MQTT connected");
      return true; 
    }

    Serial.printf("MQTT connection failed, rc=%d\n", MQTTclient.state());

    // rc > 0: der broker hat die anmeldung abgelehnt (z.b. 5 = not authorised), wiederholen hilft nicht 
    if (MQTTclient.state() > 0) return false; 

    if (attempt < MQTT_MAX_CONNECTION_ATTEMPTS) delay(MQTT_RETRY_DELAY_ms);
  }
  return false; 
}

// wandelt einen text in eine zahl um, liefert false bei ungueltigem text 
bool parseInt(const char *s, int *out) {
    char *end;
    errno = 0;

    long val = strtol(s, &end, 10);

    if (errno != 0) return false;      // Overflow / Underflow
    if (*end != '\0') return false;    // Nicht-numerische Zeichen
    if (val > INT_MAX || val < INT_MIN) return false;

    *out = (int)val;
    return true;
}


// setzt das topic aus dem "MQTT Topic root" des portals zusammen 
void CreateTopicName(void)
{
  if (WifiConnected)
  {
    // *************************** TX Topics ***************************
    TelemetryTopic  = String(mqttTopicRoot) + String("/telemetry");
  }
  return;
}
