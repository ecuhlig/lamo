// *************************************************************************************************************
// 
// wlan taster
// 
// das board schlaeft, bis der taster GPIO 0 auf HIGH zieht. dann verbindet es sich mit wifi und mqtt, verschickt 
// eine meldung ("taste gedrueckt") und schlaeft wieder ein. klappt das verschicken nicht, wacht es per timer auf und
// versucht es noch einmal (MAX_SEND_RETRIES mal im abstand von TIME_TO_SLEEP).
// 
// ablauf:  setup() -> connectNetwork() -> loop(): SendStatusData() -> handleSleepMode()
// deep sleep:   das board startet beim aufwachen neu in setup()
// light sleep:  das programm laeuft in loop() weiter und verbindet sich dort neu
// 
// ausfuehrliche beschreibung: README.md
// 
// *************************************************************************************************************

#include "Arduino.h"
#include <WiFi.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <TimeLib.h>
#include "credentials.h"
#include <NTPClient.h>
#include <WiFiUdp.h>
#include "MqttWifi.h"
#include "xiao.h"
#include <Preferences.h>

char* SW_VERSION = "2027-01-01_V02";
#define uS_TO_S_FACTOR 1000000ULL  /* Conversion factor for micro seconds to seconds */
#define TIME_TO_SLEEP  60          /* pause bis zur wiederholung einer nicht verschickten meldung (in sekunden) */
#define BUTTON_PIN_BITMASK (1ULL << WAKEUP_PIN) // WAKEUP_PIN bitmask for ext1, GPIO 0
#define MAX_SEND_RETRIES 5         /* so oft wird eine nicht verschickte meldung nach TIME_TO_SLEEP wiederholt */

// RTC_DATA_ATTR: diese variablen behalten ihren wert im deep sleep, nach reset / power on sind sie wieder 0 
RTC_DATA_ATTR int bootCount = 0;          // anzahl der starts, im deep sleep also jedes aufwachen 
RTC_DATA_ATTR int SendRetryCount = 0;     // > 0: die letzte meldung konnte noch nicht verschickt werden 
RTC_DATA_ATTR esp_sleep_wakeup_cause_t PendingWakeUpCause = ESP_SLEEP_WAKEUP_UNDEFINED;  // urspruenglicher grund dieser meldung 
const char* wakeUpReasonStr;              // wird als "WakeUp" verschickt 

// YES = deep sleep (geringster verbrauch), NO = light sleep 
#define USE_DEEP_SLEEP YES 
// for light sleep 
#include "esp_sleep.h"
#include "driver/gpio.h"



// **************************** ntp  ***************************

const char* ntpServer = "192.168.2.1" ; // "pool.ntp.org";
// zeitzone deutschland: sommerzeit vom letzten sonntag im maerz bis zum letzten sonntag im oktober
const char* timeZone = "CET-1CEST,M3.5.0,M10.5.0/3";

// NTPClient statt configTzTime: der sntp dienst wartet beim start bis zu 5 s, so lange soll das board nicht wach sein
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, ntpServer);

typedef struct {
  String dateStr;
  String timeStr;
  String timeStamp;
} myNTPStruct ;
myNTPStruct myNTPDataRecord; 

// **************************** MQTT Callbacks ***************************
// empfangene nachrichten. zur zeit ohne funktion, da kein topic abonniert wird 
void MqttCallback(char* topic, byte* payload, unsigned int length)
{ 
  if ( length > MQTT_MSG_LIMIT ) {
    Serial.printf("Message arrived for : %s\n", topic);
    Serial.printf("MQTT message too long. Length: %d bytes.", length);
    return;
  }

  String topicStr = String(topic);
  String payloadStr = String((char*)payload).substring(0, length); 

  Serial.printf("Topic: %s", topicStr.c_str()); Serial.printf(" message: %s\n", payloadStr.c_str());

  if (topicStr == ConfigTopic) {
    
    return;
  } 
}


/*
Method to print the reason by which ESP32
has been awaken from sleep
*/
const char* print_wakeup_reason(esp_sleep_wakeup_cause_t wakeup_reason){
  switch(wakeup_reason)
  {
    case ESP_SLEEP_WAKEUP_EXT0 : Serial.println("Wakeup caused by external signal using RTC_IO"); break;
    case ESP_SLEEP_WAKEUP_EXT1 : Serial.println("Wakeup caused by external signal using RTC_CNTL"); break;
    case ESP_SLEEP_WAKEUP_GPIO  : Serial.println("Wakeup caused by GPIO");  break;
    case ESP_SLEEP_WAKEUP_TIMER : Serial.println("Wakeup caused by timer"); break;
    case ESP_SLEEP_WAKEUP_TOUCHPAD : Serial.println("Wakeup caused by touchpad"); break;
    case ESP_SLEEP_WAKEUP_ULP : Serial.println("Wakeup caused by ULP program"); break;
    default : Serial.printf("Wakeup was not caused by deep sleep: %d\n",wakeup_reason); break;
  }
  return wakeupReasonToString(wakeup_reason);
}

// text fuer das feld "WakeUp": EXT1 = taster (deep sleep), GPIO = taster (light sleep), UNDEFINED = reset / power on 
const char* wakeupReasonToString(esp_sleep_wakeup_cause_t reason)
{
    switch (reason) {
        case ESP_SLEEP_WAKEUP_EXT0:      return "EXT0";
        case ESP_SLEEP_WAKEUP_EXT1:      return "EXT1";
        case ESP_SLEEP_WAKEUP_TIMER:     return "TIMER";
        case ESP_SLEEP_WAKEUP_TOUCHPAD:  return "TOUCHPAD";
        case ESP_SLEEP_WAKEUP_ULP:       return "ULP";
        case ESP_SLEEP_WAKEUP_GPIO:      return "GPIO";
        case ESP_SLEEP_WAKEUP_UART:      return "UART";
        case ESP_SLEEP_WAKEUP_WIFI:      return "WIFI";
        case ESP_SLEEP_WAKEUP_COCPU:     return "COCPU";
        // case ESP_SLEEP_WAKEUP_COCPU_TRAP:return "COCPU_TRAP";
        case ESP_SLEEP_WAKEUP_BT:        return "BT";
        case ESP_SLEEP_WAKEUP_UNDEFINED: return "UNDEFINED";
        default:                         return "UNKNOWN";
    }
}

// verbindet wifi und mqtt. wird nach jedem aufwachen aufgerufen: beim deep sleep aus setup(), beim light sleep aus loop() 
// forcePortal = true: das konfigurationsportal wird in jedem fall geoeffnet 
void connectNetwork(esp_sleep_wakeup_cause_t wakeupCause, bool forcePortal)
{
  print_wakeup_reason(wakeupCause); 

  // timer = wiederholung einer nicht verschickten meldung, dann den urspruenglichen grund melden 
  if (wakeupCause != ESP_SLEEP_WAKEUP_TIMER)
  {
    SendRetryCount = 0; 
    PendingWakeUpCause = wakeupCause; 
  }
  wakeUpReasonStr = wakeupReasonToString(PendingWakeUpCause);

  if (setUpWifiData(wakeupCause, forcePortal))
  {
    Serial.printf("Composed ClientName : %s\n" , ClientId.c_str());
    CreateTopicName();
    initMQTT();
    reconnectMQTTClient();
  }
  else
  {
    Serial.println("WiFi not connected");
  }
}

// liefert true, wenn der taster ab jetzt noch PORTAL_BUTTON_HOLD_ms lang gedrueckt bleibt. ist er nicht gedrueckt 
// oder wird er losgelassen, kehrt die funktion sofort zurueck 
bool buttonHeld(void)
{
  unsigned long start = millis();

  pinMode(WAKEUP_PIN, INPUT);
  while ((millis() - start) < PORTAL_BUTTON_HOLD_ms)
  {
    if (digitalRead(WAKEUP_PIN) == LOW) return false; 
    delay(10);
  }
  return true; 
}

// laeuft nach reset / power on und nach jedem aufwachen aus dem deep sleep 
void setup(){
  Serial.begin(115200);
  // delay(50); //Take some time to open up the Serial Monitor
  WifiConnected = false; 

  Serial.println("\n****************************** START UP ******************************");
  //Increment boot number and print it every reboot
  ++bootCount;
  Serial.println("Boot number: " + String(bootCount));
  
  setenv("TZ", timeZone, 1);
  tzset();

  // taster beim reset gedrueckt halten = portal oeffnen. nach dem deep sleep nicht, da ist es ein normaler tastendruck 
  esp_sleep_wakeup_cause_t wakeupCause = esp_sleep_get_wakeup_cause();
  bool forcePortal = (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED) && buttonHeld();

  connectNetwork(wakeupCause, forcePortal);

  yield();

  // nur light sleep: taster als aufwachquelle. beim deep sleep geschieht das in handleSleepMode() 
  if (USE_DEEP_SLEEP == NO)
  {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << GPIO_NUM_0),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        // .pull_down_en = GPIO_PULLDOWN_ENABLE,  // keeps pin LOW when idle and internal pull-down
        .pull_down_en = GPIO_PULLDOWN_DISABLE,  // keeps pin LOW when idle and internal pull-down
        .intr_type    = GPIO_INTR_DISABLE      // wakeup handles this, not ISR
    };
    gpio_config(&io_conf);
    gpio_wakeup_enable(GPIO_NUM_0, GPIO_INTR_HIGH_LEVEL);
  }
  esp_err_t result = esp_sleep_enable_gpio_wakeup();
  if (result == ESP_OK) {
      Serial.println("GPIO Wake-Up set successfully.");
  } else {
      Serial.println("Failed to set GPIO Wake-Up as wake-up source.");
  }
}

// ein durchlauf = eine meldung 
void loop(){
    bool sent = SendStatusData();

    // ab hier geht es nur beim light sleep weiter, nach einem deep sleep startet das board neu in setup() 
    esp_sleep_wakeup_cause_t wakeupCause = handleSleepMode(sent);
    connectNetwork(wakeupCause, false);
}




// verschickt die meldung als json auf <topic root>/telemetry, die felder sind in README.md beschrieben 
// liefert true, wenn die meldung an den broker uebergeben wurde. qos 0: der broker bestaetigt den empfang nicht 
bool SendStatusData()
{
    if (!MQTTclient.connected())
    {
      Serial.println("No MQTT connection, status not sent");
      return false; 
    }

    String StatusJsonString ="";
    StaticJsonDocument<256> doc;
    getNtpTime(&myNTPDataRecord);
    doc.clear();
    doc["cli"] = ClientId.c_str();
    doc["timestamp"] = myNTPDataRecord.timeStamp;
    doc["vers"]   = SW_VERSION;
    doc["Uptime"] = millis();
    doc["MqttRecon"] = MqttReconnectCounter;
    doc["Rssi"]  = WiFi.RSSI();
    doc["bootCount"]  = bootCount;
    doc["WakeUp"] = wakeUpReasonStr; 
    serializeJson(doc, StatusJsonString);
    Serial.printf("StatusData: %s\n", StatusJsonString.c_str()); 
    // nicht retained: sonst bekommt das backend nach jedem reconnect den letzten tastendruck noch einmal 
    bool sent = MQTTclient.publish(TelemetryTopic.c_str(), StatusJsonString.c_str(), false);
    if (!sent) Serial.println("MQTT publish failed");
    MQTTclient.loop();
    yield();
    delay(10);
    MQTTclient.loop();
    yield();
    delay(10);
    MQTTclient.loop();
  return sent;
}

// holt die zeit vom ntp server. ohne antwort bleiben datum und uhrzeit leer 
void getNtpTime(myNTPStruct* ntpDataRecord)
{
  time_t rawTime; 
  struct tm ti; 
  char dateStr[11];
  char timeStr[11];

  ntpDataRecord->dateStr = "";
  ntpDataRecord->timeStr = "";
  ntpDataRecord->timeStamp = "";

  if (!WifiConnected) return; 

  // ein udp paket kann verloren gehen, darum ein zweiter versuch. jeder versuch wartet max. 1 s 
  Serial.println("Getting NTP timestamp");
  if (!timeClient.update()) timeClient.update();
  if (!timeClient.isTimeSet())
  {
    Serial.println("No NTP time available, using empty timestamp");
    return; 
  }

  rawTime = timeClient.getEpochTime();
  localtime_r(&rawTime, &ti);           // in lokale zeit umwandeln

  // datum: YYYY-MM-DD ausgeben, Zeit: HH:MM:SS
  strftime(dateStr, sizeof(dateStr), "%Y-%m-%d", &ti);
  strftime(timeStr, sizeof(timeStr), "%H:%M:%S", &ti);

  ntpDataRecord->dateStr = dateStr;
  ntpDataRecord->timeStr = timeStr;
  ntpDataRecord->timeStamp = String(dateStr) + " " + timeStr + ".0";
  Serial.printf("timeStamp: %s\n", ntpDataRecord->timeStamp.c_str());
}


// trennt mqtt und wifi und legt das board schlafen 
// sent = false: das board wacht nach TIME_TO_SLEEP von selbst auf und versucht es noch einmal 
// liefert beim light sleep den grund des aufwachens, beim deep sleep kehrt die funktion nicht zurueck 
esp_sleep_wakeup_cause_t handleSleepMode(bool sent)
{

  Serial.println("**********************************************************************");
  Serial.println("*              Going to Sleep or until manual wakeup                 *");
  Serial.println("**********************************************************************");
  if (MQTTclient.connected())
  {
    for(int i=0; i<5;i++)
    {
      MQTTclient.loop();
      yield();
      delay(50);
    }
    MQTTclient.disconnect();          
  }
  timeClient.end();        // udp socket schliessen, wird bei der naechsten abfrage neu geoeffnet 
  WiFi.disconnect(true);   // 
  WiFi.mode(WIFI_OFF);     // 
  WifiConnected = false; 

  
  if (sent)
  {
    SendRetryCount = 0; 
  }
  else if (SendRetryCount < MAX_SEND_RETRIES)
  {
    SendRetryCount++; 
    Serial.printf("Status not sent, retry %d of %d in %d s\n", SendRetryCount, MAX_SEND_RETRIES, TIME_TO_SLEEP);
    esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * uS_TO_S_FACTOR);
  }
  else
  {
    Serial.println("Status not sent, giving up until the next wakeup");
    SendRetryCount = 0; 
  }
  Serial.flush();

  // aufwachquellen: immer der taster, zusaetzlich der timer, falls er oben fuer eine wiederholung gestellt wurde 

  if (USE_DEEP_SLEEP == NO)
  {
    // wird abgelehnt, wenn der pin schon HIGH ist. das zaehlt wie beim deep sleep als aufwachen durch den pin 
    esp_err_t result = esp_light_sleep_start();

    // der timer bliebe sonst fuer alle weiteren schlafphasen aktiv. SendRetryCount > 0: er wurde oben gestellt 
    if (SendRetryCount > 0) esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);

    return (result == ESP_OK) ? esp_sleep_get_wakeup_cause() : ESP_SLEEP_WAKEUP_GPIO;
  }
  else
  {
    esp_sleep_enable_ext1_wakeup(BUTTON_PIN_BITMASK,ESP_EXT1_WAKEUP_ANY_HIGH); // wake up if any of the selected pins is high 
    esp_deep_sleep_start();
  }
  return ESP_SLEEP_WAKEUP_UNDEFINED;   // wird nie erreicht 
}
