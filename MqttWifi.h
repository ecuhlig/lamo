#ifndef MQTTWIFI_H
#define MQTTWIFI_H

#include <WiFi.h>
#include <PubSubClient.h>
#include <Preferences.h>



/* ---------- WiFiManager ---------- */
bool WifiConnected; 
WiFiManager wm;
Preferences prefs;

/* ---------- Konfigurationspuffer ---------- */
// werte aus dem portal, max. laenge = groesse - 1 
char deviceName[32];
char mqttHost[64];
char mqttPort[6];
char mqttUser[32];
char mqttPass[32];
char mqttClient[32];
char mqttTopicRoot[64];

/* -------- Access Point des Konfigurationsportals --------*/

#define ACCESS_POINT_SSID "Wifi-Switch-Setup" 
#define ACCESS_POINT_PASS "12345678" 

/* -------- MQTT Daten --------*/
#define MQTT_MSG_LIMIT 256                  // laengere empfangene nachrichten werden ignoriert 
#define MQTT_BUFFER_SIZE 512                // topic + nachricht, die 256 bytes der library sind zu knapp 
#define MQTT_MAX_CONNECTION_ATTEMPTS 3      // verbindungsversuche pro aufwachen 
#define MQTT_RETRY_DELAY_ms 500             // pause zwischen zwei versuchen 
#define MQTT_SOCKET_TIMEOUT_s 3             // max. wartezeit auf eine antwort des brokers 

/* -------- WiFi Daten --------*/
#define WIFI_CONNECT_TIMEOUT_s 10           // max. wartezeit pro verbindungsversuch 
#define WIFI_CONNECT_RETRIES 2              // verbindungsversuche pro aufwachen 
#define WIFI_PORTAL_TIMEOUT_s 120            // so lange bleibt das konfigurationsportal offen 

extern WiFiClient espClient;
extern PubSubClient MQTTclient;

String ClientId;

#define SiteId "frans/"                     // zur zeit nicht benutzt, das topic kommt aus dem portal 

unsigned long MqttReconnectCounter;         // mqtt verbindungsversuche seit dem aufwachen 

// TX
String TelemetryTopic; 

// zur zeit nicht benutzt 
String Switch_0_Status_Topic;
String Switch_1_Status_Topic;
String Switch_2_Status_Topic;

// RX, zur zeit nicht benutzt 
String ConfigTopic;

void CreateTopicName(void); 
void CreateClientName(char *buffer, size_t size); 
void closePortalIfWifiUnchanged(void);
bool setUpWifiData(esp_sleep_wakeup_cause_t wakeupCause, bool forcePortal);
bool reconnectMQTTClient(void);
void initMQTT(void);
#endif