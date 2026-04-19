#include <Arduino.h>
#include <Bounce2.h>
#include <SPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <TimerScreen.h>

// ESP32 WROOM32 Lolin Pinout: https://www.mischianti.org/wp-content/uploads/2020/11/ESP32-WeMos-LOLIN32-pinout-mischianti.png
// More Details: https://www.mischianti.org/2021/07/30/esp32-wemos-lolin32-lite-high-resolution-pinout-and-specs/
#define TRIGGER_PIN 2                   //connect to GND
#define RACING_LED 17                   //connect negative/cathode lead to GND
#define RACING_LED_CHANNEL 1
#define GATESTATUS_LED 16               //connect negative/cathode lead to GND
#define GATESTATUS_LED_CHANNEL 0        //for PWM Dimming
#define MODESWITCH_PIN 12               //connect to GND
#define EXTRABUTTON_PIN 14              //future use, connect to GND
#define SENSOR_THRESHOLD 3500
#define MAX_RACE_TIME_IN_SECONDS 9.9999
#define BRIGHTNESS_LOW 10
#define BRIGHTNESS_OFF 0

// WiFi Access Point Configuration
#define WIFI_ENABLED true
#define WIFI_AP_SSID "GirlScoutDerby"
#define WIFI_AP_PASS "raceday2026"
#define WIFI_AP_CHANNEL 6
#define WIFI_MAX_CLIENTS 8

// Serial Protocol Mode — true for DerbyNet (MiscJunk PDT), false for GPRM
#define DERBYNET_MODE true

// https://grandprix-software-central.com/index.php/software/faq/faq/95-gprm-custom - Details for GPRM
#define COMMAND_GATE_CHECK 'G'                         //This command will ask the timer to check if the start gate is open or not.
#define COMMAND_TIMER_RESET 'R'                        //This command will tell the timer to reset itself so it is ready for the next heat. Any results or indications of finish order should be cleared from the computer screen and the timer's display.
#define COMMAND_FORCE_DATA_SEND 'F'                    //This command is used if you want to halt the timing (e.g. a car doesn't finish or there is an empty lane). If supported by the timer, pressing the Escape key will prompt the timer to return whatever data that it does have. In this case, any cars that had not finished will be given the maximum time. This command is not necessary if the timer sends the data for a lane as soon as the lane has finished timing. If the timer doesn't support this command, then you must wait until the timer times out before the results will be displayed on screen.
#if DERBYNET_MODE
  const char *RESPONSE_TIMER_READY = "K";
  const char *RESPONSE_GATE_OPEN = "O";
  const char *RESPONSE_GATE_CLOSED = "";
  const char *RESPONSE_TIMER_STARTED_MESSAGE = "B";
  const char *RESULT_SEPARATOR = "=";
#else
  const char *RESPONSE_TIMER_READY = "READY";
  const char *RESPONSE_GATE_OPEN = "GATE OPEN";
  const char *RESPONSE_GATE_CLOSED = "GATE CLOSED";
  const char *RESPONSE_TIMER_STARTED_MESSAGE = "RACING";
  const char *RESULT_SEPARATOR = " ";
#endif
const uint8_t LANE_PINS[8] = {33, 32, 39, 36, 34, 35, 25, 26}; // 1st four are right, unsure about the rest
const short SCREENMODE_LANETIMES = 0;
const short SCREENMODE_SENSOR_OUTPUT = 1;
const short SCREENMODE_LANE_SUMMARY = 2;
const short SCREENMODE_SOFTWARE_IS_RACE_READY = 3;
const unsigned long MAX_LONG = 4294967295;
short LED_PIN = LED_BUILTIN;

using namespace std;

enum LaneStatus
{
  Racing,
  Finished,
  TooSlow,
  NotInUse // lane cannot be found during boot
};
enum TriggerStatus // aka Gate
{
  ReadyToRelease,
  Released
};
enum RaceStatus
{
  Idle,
  RaceInProgress,
  RaceDone
};
struct LaneInfo
{
  unsigned int pin;
  int laneNumber;
  LaneStatus status;
  unsigned long finishTime;
  unsigned long raceDuration;
};


// Global Variables
RaceStatus raceStatus;
TriggerStatus triggerStatus;

unsigned long raceBegin = 0;
unsigned long raceEnd = 0;
short NUM_LANES = 4; // Number of lanes the device is capable to monitor.
short screenMode = 0; 

TimerScreen screen;
Bounce trigger = Bounce();
Bounce screenModeButton = Bounce();
Bounce extraButton = Bounce();
vector<LaneInfo> Lanes; // essentially an array of Lanes

#if WIFI_ENABLED
WebServer webServer(80);
String webResultsJSON = "[]";
String webRaceStatus = "idle";
unsigned long webRaceCount = 0;
unsigned long webLastUpdateMs = 0;
void handleWebRoot();
void handleWebAPI();
void handleWebAPIStatus();
void updateWebResults();
#endif

// Computes the time in seconds from beginning of race
float getTimeInSeconds(long durationInMicros)
{
  return (durationInMicros / 1000000.0);
}

// Computes the time in seconds from beginning of race
unsigned long computeDuration(unsigned long raceBeginTime, unsigned long endTime)
{
  unsigned long durationInMicros = 0;
  if (endTime < raceBeginTime)
  {
    // We overflowed the micros() limit (about every 50 minutes of ON time)
    durationInMicros = (MAX_LONG - raceBeginTime) + endTime;
  }
  else
  {
    durationInMicros = endTime - raceBeginTime;
  }
  return durationInMicros;
}

RaceStatus checkForTooLongOfARace()
{
  unsigned long currentMicros = micros();
  long currentDuration = computeDuration(raceBegin, currentMicros);
  if (getTimeInSeconds(currentDuration) > MAX_RACE_TIME_IN_SECONDS)
  {
    // Abort race, too long;
    for (auto& lane : Lanes)
    {
      if (lane.status != Finished)
      {
        lane.raceDuration = (MAX_RACE_TIME_IN_SECONDS * 1000000);
        lane.finishTime = 0;
        lane.status = TooSlow;
      }
    }
    raceEnd = currentMicros;
    return RaceDone;
  }
  return RaceInProgress;
}

RaceStatus pollLanes()
{
  // Poll lanes
  unsigned short int finishCount = 0;
  unsigned long currentMicros = micros();
  for (auto& lane : Lanes)
  {
    if (lane.status == Racing)
    {
      uint16_t sensorValue = analogRead(LANE_PINS[lane.pin]);
      // if (random(1, 10000) > 3) sensorValue = SENSOR_THRESHOLD + 1; //introduce some randomness for testing the sort. hey, wheres the unit tests?
      if (sensorValue < SENSOR_THRESHOLD)
      {
        // Sensor tripped, record time
        lane.finishTime = currentMicros;
        lane.raceDuration = computeDuration(raceBegin, currentMicros);
        lane.status = Finished;
        finishCount++;
      }
    }
    else
    {
      // Lane is already finished
      finishCount++;
    }
  }
  if (finishCount >= NUM_LANES)
  {
    raceEnd = micros();
    return RaceDone;
  }

  return checkForTooLongOfARace();
}

void initializeLanesForRacing(LaneStatus newLaneStatus)
{
  for (auto& lane : Lanes)
  {
    lane.finishTime = 0;
    lane.raceDuration = 0;
    lane.status = newLaneStatus;
  }
}

TriggerStatus getTriggerStatus(int input)
{
  if (input == LOW)
  {
    return ReadyToRelease;
  }
  return Released;
}

void AdjustIndicatorLED(short channel, short brightness) {
  ledcWrite(channel, brightness);
}

void detectPresenceOfLanes() {
    // Clear and reserve space in the Lanes vector/array
    Lanes.clear();
    Lanes.reserve(NUM_LANES);
    
    // Detect and register lanes
    unsigned short int activeLaneCount = 0;
    for (unsigned short int i = 0; i < NUM_LANES; i++)
    {
      uint16_t sensorValue = analogRead(LANE_PINS[i]);
      LaneStatus ls = Finished;
      if (sensorValue < SENSOR_THRESHOLD) {
        ls = NotInUse;
      } else {
        activeLaneCount++;
      }
      Lanes.push_back((struct LaneInfo){.pin=i, .laneNumber=i+1, .status=ls, .finishTime = 0, .raceDuration = 0});
    }
  
    char buffer[200]; 
    String result;
    result.clear(); 
    
    sprintf(buffer,"Detected\n%d Lanes\n", activeLaneCount);
    result.concat(buffer);

    // List Lane Numbers
    for (auto& lane : Lanes)
    {
      sprintf(buffer,"%i", lane.laneNumber);
      result.concat(buffer);
    }

    result.concat('\n');

    // List Lane Status
    for (auto& li : Lanes)
    {
      if (li.status == NotInUse) {
        sprintf(buffer,"X");
      } else {
        sprintf(buffer,"%i", li.laneNumber);
      }

      result.concat(buffer);
    }

    // Output to Screen
    Serial.println(result);
    screen.displayResults(result);
}

void setup()
{
  Serial.begin(9600);
  raceStatus = Idle;

  // LED SETUP
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // INDICATOR LED SETUP, driven by PWM
  ledcSetup(GATESTATUS_LED_CHANNEL, 2500, 8);
  ledcSetup(RACING_LED_CHANNEL, 2500, 8);
  ledcAttachPin(GATESTATUS_LED, GATESTATUS_LED_CHANNEL);
  ledcAttachPin(RACING_LED, RACING_LED_CHANNEL);

  // Screen Setup
  screen = TimerScreen();
  screen.setup();
  screen.print("Booted...");

  // Gate/Trigger Setup
  trigger.attach(TRIGGER_PIN, INPUT_PULLUP); // USE EXTERNAL PULL-UP
  trigger.interval(5); // DEBOUNCE INTERVAL IN MILLISECONDS
  trigger.update();
  triggerStatus = getTriggerStatus(trigger.read());

  // Screen Mode Button Toggler Setup
  screenModeButton.attach(MODESWITCH_PIN, INPUT_PULLUP); // USE EXTERNAL PULL-UP
  screenModeButton.interval(100); // DEBOUNCE INTERVAL IN MILLISECONDS
  screenModeButton.update();

  // Extra Button Setup
  extraButton.attach(EXTRABUTTON_PIN, INPUT_PULLUP); // USE EXTERNAL PULL-UP
  extraButton.interval(100); // DEBOUNCE INTERVAL IN MILLISECONDS
  extraButton.update();

  detectPresenceOfLanes();

#if WIFI_ENABLED
  WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS, WIFI_AP_CHANNEL, 0, WIFI_MAX_CLIENTS);
  IPAddress apIP = WiFi.softAPIP();
  Serial.print("WiFi AP started: "); Serial.println(WIFI_AP_SSID);
  Serial.print("Browse to: http://"); Serial.println(apIP);
  char wifiBuf[80];
  sprintf(wifiBuf, "WiFi:\n%s\n%s", WIFI_AP_SSID, apIP.toString().c_str());
  screen.print(wifiBuf);
  delay(2000);
  webServer.on("/", handleWebRoot);
  webServer.on("/api/results", handleWebAPI);
  webServer.on("/api/status", handleWebAPIStatus);
  webServer.begin();
#endif

}

// Sorting Functions
auto laneTimeSorterFunction = [](LaneInfo a, LaneInfo b) { return a.raceDuration < b.raceDuration; };
auto laneNumberSorterFunction = [](LaneInfo a, LaneInfo b) { return a.laneNumber < b.laneNumber; };

void outputRaceTimes()
{
  char buffer[200];
  String result;
  result.clear(); 
  
  sort(Lanes.begin(), Lanes.end(), laneTimeSorterFunction);

  for (auto& lane : Lanes) {
    sprintf(buffer,"%d%s%3.4f\n", lane.laneNumber, RESULT_SEPARATOR, getTimeInSeconds(lane.raceDuration));
    result.concat(buffer);
  }
  Serial.println(result);
  screen.displayResults(result);
#if WIFI_ENABLED
  updateWebResults();
#endif
}

void outputSensorReadouts()
{
  char buffer[200];
  String result;
  result.clear();

  sort(Lanes.begin(), Lanes.end(), laneNumberSorterFunction);

  for (auto& lane : Lanes)
  {
    uint16_t sensorValue = analogRead(LANE_PINS[lane.pin]);
    sprintf(buffer,"%d %d\n", lane.laneNumber, sensorValue);
    result.concat(buffer);
  }
  screen.displaySensorReadout(result);
}


void updateLEDs()
{
  if (raceStatus == RaceInProgress)
  {
    digitalWrite(LED_PIN, LOW);
    AdjustIndicatorLED(RACING_LED_CHANNEL, BRIGHTNESS_LOW);
  }
  else
  {
    digitalWrite(LED_PIN, HIGH);
    AdjustIndicatorLED(RACING_LED_CHANNEL, BRIGHTNESS_OFF);
  }

  if (triggerStatus == ReadyToRelease) {
    AdjustIndicatorLED(GATESTATUS_LED_CHANNEL, BRIGHTNESS_LOW);
  }
  else 
  {
    AdjustIndicatorLED(GATESTATUS_LED_CHANNEL, BRIGHTNESS_OFF);
  }
}

void processCurrentScreenMode() {
  switch (screenMode)
  {
    case SCREENMODE_LANETIMES:
      outputRaceTimes();
      break;
    case SCREENMODE_SENSOR_OUTPUT:
      detectPresenceOfLanes();
      break;
    case SCREENMODE_LANE_SUMMARY:
      detectPresenceOfLanes();
      break;
    case SCREENMODE_SOFTWARE_IS_RACE_READY:
      screen.print("Software\nawaiting\nrace\nstart.");
      break;
    default:
      Serial.println("Unknown screenMode");
      break;
  }
}

void loop()
{

  // Check for Gate Trigger
  trigger.update();
  if (trigger.changed())
  {
    int debouncedTriggerInput = trigger.read();
    triggerStatus = getTriggerStatus(debouncedTriggerInput);
    if (raceStatus != RaceInProgress && triggerStatus == Released)
    {
      raceBegin = micros();
      initializeLanesForRacing(Racing);
      Serial.println(RESPONSE_TIMER_STARTED_MESSAGE);
      raceStatus = RaceInProgress;
#if WIFI_ENABLED
      webRaceStatus = "racing";
#endif
      screenMode = SCREENMODE_LANETIMES;
      screen.print("Race\nIn\nProgress");
      updateLEDs();
    }
  }

  // Button Presses
  extraButton.update();
  screenModeButton.update();

  if (extraButton.read() == LOW) {
    // Print message so user doens't think button is broken.
    // Shown only when button is held.
    screen.print("This\nbutton\ndoes\nnothing.");
  } else {
    if (screenModeButton.fell())
    {
      screenMode++;
      if(screenMode > 2) screenMode = 0;
      processCurrentScreenMode();
    }

    if(screenMode == SCREENMODE_SENSOR_OUTPUT) {
      outputSensorReadouts();
    }
  }

  if (extraButton.rose()) {
    // Returns screen to prior state
    processCurrentScreenMode();
  }

  // Update the LEDs to proper status
  updateLEDs();

  // Handle state changes
  switch (raceStatus)
  {
  case RaceInProgress:
    raceStatus = pollLanes();
    break;
  case RaceDone:
    screenMode = SCREENMODE_LANETIMES;
    outputRaceTimes();
    raceStatus = Idle;
#if WIFI_ENABLED
    webRaceStatus = "done";
    webRaceCount++;
#endif
    break;
  case Idle:
    break;
  default:
    Serial.println("Unknown Status");
    break;
  }

  // Sniff for incoming commands from software via the serial connection
  int incomingByte = 0; // for incoming serial data
  if (Serial.available() > 0)
  {
    // Read the incoming byte
    incomingByte = Serial.read();
    switch (incomingByte)
    {
    case COMMAND_GATE_CHECK:
      if (triggerStatus == ReadyToRelease)
      {
        #if DERBYNET_MODE
        // PDT protocol: silence means gate is closed
        #else
        Serial.println(RESPONSE_GATE_CLOSED);
        #endif
      }
      else
      {
        Serial.println(RESPONSE_GATE_OPEN);
      }
      break;
    case COMMAND_FORCE_DATA_SEND:
      outputRaceTimes(); //TODO This really isn't fully/properly implemented.
      break;
    case COMMAND_TIMER_RESET:
      initializeLanesForRacing(Finished);
      if (triggerStatus == ReadyToRelease)
      {
        Serial.println(RESPONSE_TIMER_READY);
        screenMode = SCREENMODE_SOFTWARE_IS_RACE_READY;
        raceStatus = Idle;
        processCurrentScreenMode();
      }
      else
      {
        Serial.println(RESPONSE_GATE_OPEN); 
      }
    default:
      break;
    }
  }

#if WIFI_ENABLED
  webServer.handleClient();
#endif
}

// ── WiFi Handler Functions ─────────────────────────────────────────────────

#if WIFI_ENABLED

void updateWebResults() {
  sort(Lanes.begin(), Lanes.end(), laneTimeSorterFunction);
  String json = "[";
  for (unsigned int i = 0; i < Lanes.size(); i++) {
    if (i > 0) json += ",";
    char timeBuf[16];
    sprintf(timeBuf, "%.4f", getTimeInSeconds(Lanes[i].raceDuration));
    const char *st = Lanes[i].status == Finished  ? "finished" :
                     Lanes[i].status == TooSlow    ? "tooslow"  :
                     Lanes[i].status == NotInUse   ? "notinuse" : "racing";
    json += "{\"lane\":" + String(Lanes[i].laneNumber) +
            ",\"place\":" + String(i + 1) +
            ",\"time\":" + String(timeBuf) +
            ",\"status\":\"" + st + "\"}";
  }
  json += "]";
  webResultsJSON = json;
  webLastUpdateMs = millis();
}

void handleWebAPI() {
  webServer.send(200, "application/json", webResultsJSON);
}

void handleWebAPIStatus() {
  String json = "{\"status\":\"" + webRaceStatus +
                "\",\"heat\":" + String(webRaceCount) +
                ",\"updatedMs\":" + String(webLastUpdateMs) + "}";
  webServer.send(200, "application/json", json);
}

void handleWebRoot() {
  // Mobile-friendly race results page.  All dynamic data injected via fetch() using
  // textContent / safe DOM methods — no innerHTML with untrusted input.
  String html = F(
    "<!DOCTYPE html>"
    "<html lang='en'>"
    "<head>"
    "<meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1'>"
    "<title>Girl Scout Derby Timer</title>"
    "<style>"
    "*{box-sizing:border-box;margin:0;padding:0}"
    "body{background:#0c1220;color:#e8eaf6;font-family:system-ui,sans-serif;"
         "min-height:100vh;display:flex;flex-direction:column;align-items:center;padding:16px}"
    "h1{font-size:1.4rem;letter-spacing:.05em;margin-bottom:4px;color:#90caf9}"
    ".ssid{font-size:.75rem;color:#546e7a;margin-bottom:16px}"
    "#banner{width:100%;max-width:480px;border-radius:10px;padding:12px 16px;"
            "font-size:1.1rem;font-weight:700;text-align:center;margin-bottom:16px;"
            "transition:background .4s,color .4s}"
    ".b-idle{background:#263238;color:#78909c}"
    ".b-racing{background:#b71c1c;color:#fff;animation:pulse 1s infinite}"
    ".b-done{background:#1b5e20;color:#a5d6a7}"
    "@keyframes pulse{0%,100%{opacity:1}50%{opacity:.6}}"
    "#lanes{width:100%;max-width:480px;display:flex;flex-direction:column;gap:10px}"
    ".lane{background:#131f2e;border-radius:10px;padding:14px 16px;"
           "display:flex;align-items:center;gap:14px;border:1px solid #1e2d40}"
    ".place{font-size:1.6rem;font-weight:900;width:36px;text-align:center;flex-shrink:0}"
    ".p1{color:#ffd700}.p2{color:#c0c0c0}.p3{color:#cd7f32}.p4{color:#546e7a}"
    ".lane-num{font-size:.8rem;color:#546e7a;flex-grow:1}"
    ".time{font-family:monospace;font-size:1.25rem;color:#b3e5fc;letter-spacing:.04em}"
    ".heat{font-size:.8rem;color:#455a64;margin-top:16px}"
    "</style>"
    "</head>"
    "<body>"
    "<h1>Girl Scout Derby Timer</h1>"
  );
  html += "<div class='ssid'>WiFi: ";
  html += WIFI_AP_SSID;
  html += "</div>";
  html += F(
    "<div id='banner' class='b-idle'>Waiting for race&#8230;</div>"
    "<div id='lanes'></div>"
    "<div class='heat' id='heat'></div>"
    "<script>"
    "var PLACE_SYM=['#1','#2','#3','#4'];"
    "var PLACE_CLS=['p1','p2','p3','p4'];"
    "function refresh(){"
      "Promise.all([fetch('/api/results'),fetch('/api/status')])"
      ".then(function(rs){return Promise.all([rs[0].json(),rs[1].json()])})"
      ".then(function(data){"
        "var results=data[0],status=data[1];"
        "var banner=document.getElementById('banner');"
        "if(status.status==='racing'){"
          "banner.className='b-racing';banner.textContent='RACING!';"
        "}else if(status.status==='done'){"
          "banner.className='b-done';banner.textContent='FINISHED';"
        "}else{"
          "banner.className='b-idle';banner.textContent='Waiting for race\u2026';"
        "}"
        "var sorted=results.slice().sort(function(a,b){return a.time-b.time;});"
        "var lanesEl=document.getElementById('lanes');"
        "while(lanesEl.firstChild)lanesEl.removeChild(lanesEl.firstChild);"
        "sorted.forEach(function(lane,i){"
          "var div=document.createElement('div');div.className='lane';"
          "var pl=document.createElement('span');"
          "pl.className='place '+(PLACE_CLS[i]||'p4');"
          "pl.textContent=PLACE_SYM[i]||'#'+(i+1);"
          "var ln=document.createElement('span');ln.className='lane-num';"
          "ln.textContent='Lane '+lane.lane;"
          "var tm=document.createElement('span');tm.className='time';"
          "tm.textContent=lane.time.toFixed(4)+'s';"
          "div.appendChild(pl);div.appendChild(ln);div.appendChild(tm);"
          "lanesEl.appendChild(div);"
        "});"
        "var heatEl=document.getElementById('heat');"
        "heatEl.textContent=status.heat>0?'Heat #'+status.heat:'';"
      "}).catch(function(){});"
    "}"
    "refresh();"
    "setInterval(refresh,1500);"
    "</script>"
    "</body></html>"
  );
  webServer.send(200, "text/html", html);
}

#endif
