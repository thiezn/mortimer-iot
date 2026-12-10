C++



// Merged Weather Station (Anemometer + Rain Gauge + DHT-22) for Arduino Nano 33 IoT

// Low-power modified version: 20s interval + WiFi power management between sends

#include <SPI.h>

#include <WiFiNINA.h>

#include <DHT.h>



int status = WL_IDLE_STATUS; // WiFi radio status



// --- Power Management Configuration ---

const bool USE_WIFI_LOW_POWER_MODE = true;       // Enable NINA low power mode while active

const bool SHUTDOWN_WIFI_BETWEEN_SENDS = true;   // Call WiFi.end() between 20s telemetry sends



// --- Server Configuration ---

const char server[] = "pap.mortimer.nl";   // Target domain (DNS will resolve this)

const char resource[] = "/api/v1/weather"; // API endpoint path

const char ssid[] = "xxx";

const char pass[] = "xxx";

const char apiKey[] = "xxx";

const int port = 443; // Public HTTPS port



// --- Timezone Configuration ---

// CET = +3600s (UTC+1), CEST = +7200s (UTC+2)

const long TIMEZONE_OFFSET_SECONDS = 3600L;

const unsigned long SECONDS_PER_DAY = 86400UL;

const unsigned long MIN_VALID_EPOCH = 1700000000UL;



// Instantiate the secure WiFi client

WiFiSSLClient sslClient;



// --- Sensor Pin Configurations ---

#define DHTPIN 8                   // Digital pin D8 (DHT22)

#define DHTTYPE DHT22              // DHT 22 (AM2302)

const uint8_t HALL_PIN = 2;        // Digital pin D2 (KY-003 Anemometer, interrupt capable)

const uint8_t RAIN_SENSOR_PIN = 3; // Digital pin D3 (KY-003 Rain Gauge, interrupt capable)



// --- Rain Gauge Calibration ---

const float MM_PER_TIP = 0.64f;

const unsigned long RAIN_DEBOUNCE_MS = 150; // Ignore bounce/chatter within 150 ms



// Instantiate DHT sensor

DHT dht(DHTPIN, DHTTYPE);



// --- Anemometer ISR Variables ---

volatile unsigned long lastPulseMicros = 0;

volatile unsigned long pulseIntervalMicros = 0;

volatile bool newPulse = false;



// --- Rain Gauge ISR & Tracking Variables ---

volatile unsigned long tipCount = 0;

volatile unsigned long lastInterruptMs = 0;



unsigned long lastLoggedTips = 0;

unsigned long lastTipTimeMs = 0;

unsigned long lastReportedTips = 0;

unsigned long dailyStartTips = 0;

long currentLocalDay = -1L;



// --- Timing & Sensor Intervals ---

unsigned long previousMillis = 0;

const unsigned long interval = 20000UL; // Send telemetry every 20 seconds (20000 ms)



void sleepWiFiRadio() {

  sslClient.stop();

  if (SHUTDOWN_WIFI_BETWEEN_SENDS) {

    WiFi.end();

    status = WL_IDLE_STATUS;

    Serial.println(F("WiFi radio stopped (WiFi.end) until next cycle."));

  }

}



// Anemometer Interrupt Service Routine

void pulseISR() {

  unsigned long now = micros();

  unsigned long timeSinceLast = now - lastPulseMicros;



  // Debouncing: Ignore false triggers under 10 ms (max 6000 RPM)

  if (timeSinceLast > 10000) {

    pulseIntervalMicros = timeSinceLast;

    lastPulseMicros = now;

    newPulse = true;

  }

}



// Rain Gauge Interrupt Service Routine

void onBucketTip() {

  unsigned long now = millis();

  if (now - lastInterruptMs >= RAIN_DEBOUNCE_MS) {

    tipCount++;

    lastInterruptMs = now;

  }

}



unsigned long getSafeTipCount() {

  noInterrupts();

  unsigned long count = tipCount;

  interrupts();

  return count;

}



// Returns local calendar day index since Unix epoch, or -1 if WiFi time is unavailable

long getLocalDayNumber() {

  if (WiFi.status() != WL_CONNECTED) {

    return -1L;

  }



  unsigned long epoch = WiFi.getTime();

  if (epoch < MIN_VALID_EPOCH) {

    return -1L;

  }



  long localEpoch = static_cast<long>(epoch) + TIMEZONE_OFFSET_SECONDS;

  if (localEpoch < 0) {

    return -1L;

  }



  return localEpoch / static_cast<long>(SECONDS_PER_DAY);

}



void updateDailyRainWindow(unsigned long currentTips) {

  long localDay = getLocalDayNumber();

  if (localDay < 0) {

    return; // Wait until WiFi time is available

  }



  if (currentLocalDay < 0) {

    // First valid time sync: anchor current day without resetting accumulated tips

    currentLocalDay = localDay;

    return;

  }



  if (localDay != currentLocalDay) {

    unsigned long completedDayTips = currentTips - dailyStartTips;

    float completedDayMm = completedDayTips * MM_PER_TIP;



    Serial.print(F("Local Midnight Rollover | Previous Day Rainfall: "));

    Serial.print(completedDayMm, 2);

    Serial.println(F(" mm | Resetting 24h counter."));



    dailyStartTips = currentTips;

    currentLocalDay = localDay;

  }

}



void logNewRainTips(unsigned long currentTips, unsigned long now) {

  if (currentTips > lastLoggedTips) {

    unsigned long newTips = currentTips - lastLoggedTips;

    float totalRainfallMm = currentTips * MM_PER_TIP;

    float dailyRainfallMm = (currentTips - dailyStartTips) * MM_PER_TIP;



    Serial.print(F("Rain Tip #"));

    Serial.print(currentTips);

    Serial.print(F(" (+"));

    Serial.print(newTips);

    Serial.print(F(") | Total Rainfall: "));

    Serial.print(totalRainfallMm, 2);

    Serial.print(F(" mm | 24h Rainfall: "));

    Serial.print(dailyRainfallMm, 2);

    Serial.println(F(" mm"));



    if (lastTipTimeMs > 0 && (now > lastTipTimeMs)) {

      float elapsedHours = (now - lastTipTimeMs) / 3600000.0f;

      if (elapsedHours > 0.0f) {

        float instantRateMmHr = (newTips * MM_PER_TIP) / elapsedHours;

        Serial.print(F("  Estimated intensity since last tip: "));

        Serial.print(instantRateMmHr, 1);

        Serial.println(F(" mm/h"));

      }

    }



    lastTipTimeMs = now;

    lastLoggedTips = currentTips;

  }

}



void setup() {

  Serial.begin(115200);

  unsigned long startWait = millis();

  while (!Serial && (millis() - startWait < 3000)) {

    // Wait up to 3 seconds for serial port connection without blocking headless operation

  }



  Serial.println(F("--- Arduino Nano 33 IoT Weather Station Setup ---"));



  dailyStartTips = 0;

  currentLocalDay = -1L;



  // Initialize DHT sensor

  dht.begin();



  // Initialize Hall Effect sensor pins and attach interrupts

  pinMode(HALL_PIN, INPUT_PULLUP);

  attachInterrupt(digitalPinToInterrupt(HALL_PIN), pulseISR, FALLING);



  pinMode(RAIN_SENSOR_PIN, INPUT_PULLUP);

  attachInterrupt(digitalPinToInterrupt(RAIN_SENSOR_PIN), onBucketTip, FALLING);



  Serial.print(F("Rain gauge resolution: "));

  Serial.print(MM_PER_TIP, 2);

  Serial.println(F(" mm/tip"));



  // Connect for initial setup and time sync, then sleep radio if configured

  connectToWiFi();

  updateDailyRainWindow(getSafeTipCount());

  sleepWiFiRadio();

}



void loop() {

  unsigned long currentMillis = millis();

  unsigned long currentTips = getSafeTipCount();



  // Log rain tips immediately as they occur (midnight check runs when WiFi is up)

  updateDailyRainWindow(currentTips);

  logNewRainTips(currentTips, currentMillis);



  // Non-blocking timer for reading sensors and posting payload every 20 seconds

  if (currentMillis - previousMillis >= interval) {

    previousMillis = currentMillis;



    // 1. Read Temperature and Humidity from DHT22

    float humidity = dht.readHumidity();

    float temperature = dht.readTemperature();



    if (isnan(humidity) || isnan(temperature)) {

      Serial.println(F("Failed to read from DHT sensor!"));

      return;

    }



    // 2. Safely capture Anemometer data

    unsigned long capturedInterval;

    bool receivedPulse;

    unsigned long capturedLastPulseMicros;



    noInterrupts();

    capturedInterval = pulseIntervalMicros;

    receivedPulse = newPulse;

    capturedLastPulseMicros = lastPulseMicros;

    newPulse = false;

    interrupts();



    float rpm = 0.0f;

    // Zero out speed if no pulse occurred in the last 2.5 seconds

    if (!receivedPulse && (micros() - capturedLastPulseMicros > 2500000UL)) {

      rpm = 0.0f;

    } else if (capturedInterval > 0) {

      rpm = 60000000.0f / capturedInterval;

    }



    // Convert RPM to wind speed (km/h)

    float speedKmh = rpm * 14.0f * 0.00377f * 1.31f;



    // 3. Calculate total, 24h, and interval rainfall in mm

    unsigned long tipsSinceLastReport = currentTips - lastReportedTips;

    lastReportedTips = currentTips;



    unsigned long tipsIn24h = currentTips - dailyStartTips;

    float totalRainfallMm = currentTips * MM_PER_TIP;

    float dailyRainfallMm = tipsIn24h * MM_PER_TIP;

    float intervalRainfallMm = tipsSinceLastReport * MM_PER_TIP;



    // 4. Print Local Output

    Serial.print(F("Humidity: "));

    Serial.print(humidity, 1);

    Serial.print(F("% | Temp: "));

    Serial.print(temperature, 1);

    Serial.print(F("°C | RPM: "));

    Serial.print(rpm, 1);

    Serial.print(F(" | Wind Speed: "));

    Serial.print(speedKmh, 2);

    Serial.print(F(" km/h | Rain Total: "));

    Serial.print(totalRainfallMm, 2);

    Serial.print(F(" mm | 24h Rain: "));

    Serial.print(dailyRainfallMm, 2);

    Serial.println(F(" mm"));



    // 5. Wake/connect WiFi, send telemetry over HTTPS, then put WiFi back to sleep

    if (WiFi.status() != WL_CONNECTED) {

      connectToWiFi();

    }

    updateDailyRainWindow(currentTips);

    sendMeasurements(temperature, humidity, speedKmh, totalRainfallMm, dailyRainfallMm, intervalRainfallMm);

    sleepWiFiRadio();

  }

}



void sendMeasurements(float temp, float hum, float windSpeed, float totalRainMm, float dailyRainMm, float intervalRainMm) {

  Serial.println(F("\n--- Sending Data via HTTPS POST ---"));



  // Construct JSON payload with all metrics

  String jsonPayload = "{\"temperature\":" + String(temp, 2) +

                       ",\"humidity\":" + String(hum, 2) +

                       ",\"wind_speed\":" + String(windSpeed, 2) +

                       ",\"rainfall_mm\":" + String(totalRainMm, 2) +

                       ",\"rainfall_24h_mm\":" + String(dailyRainMm, 2) +

                       ",\"rainfall_interval_mm\":" + String(intervalRainMm, 2) + "}";



  if (ensureServerConnection()) {

    sslClient.print(F("POST "));

    sslClient.print(resource);

    sslClient.println(F(" HTTP/1.1"));



    sslClient.print(F("Host: "));

    sslClient.println(server);



    sslClient.print(F("X-API-Key: "));

    sslClient.println(apiKey);

    sslClient.println(F("Content-Type: application/json"));

    sslClient.println(SHUTDOWN_WIFI_BETWEEN_SENDS ? F("Connection: close") : F("Connection: keep-alive"));



    sslClient.print(F("Content-Length: "));

    sslClient.println(jsonPayload.length());



    // Empty line signals end of headers

    sslClient.println();



    // Send payload

    sslClient.print(jsonPayload);

    sslClient.flush();



    // Parse server response

    int statusCode = -1;

    int contentLength = -1;

    bool closeConnection = SHUTDOWN_WIFI_BETWEEN_SENDS;



    while (sslClient.connected()) {

      String line = sslClient.readStringUntil('\n');

      if (line.startsWith("HTTP/1.1")) {

        Serial.print(F("Server Response Status: "));

        Serial.println(line);

        int firstSpace = line.indexOf(' ');

        if (firstSpace >= 0 && line.length() >= firstSpace + 4) {

          statusCode = line.substring(firstSpace + 1, firstSpace + 4).toInt();

        }

      }

      if (line.startsWith("Connection: close") || line.startsWith("connection: close")) {

        closeConnection = true;

      }

      if (line.startsWith("Content-Length: ") || line.startsWith("content-length: ")) {

        contentLength = line.substring(15).toInt();

      }

      if (line == "\r") {

        break; // Headers finished

      }

    }



    String responseBody;

    if (contentLength > 0) {

      while (responseBody.length() < static_cast<unsigned int>(contentLength) && sslClient.connected()) {

        while (sslClient.available() && responseBody.length() < static_cast<unsigned int>(contentLength)) {

          responseBody += static_cast<char>(sslClient.read());

        }

      }

    } else {

      responseBody = sslClient.readString();

    }



    if (responseBody.length() > 0) {

      Serial.println(F("Response Body:"));

      Serial.println(responseBody);

    }



    if (closeConnection) {

      sslClient.stop();

    }



    if (statusCode >= 200 && statusCode < 300) {

      Serial.println(F("Measurement accepted by server."));

    } else {

      Serial.print(F("Measurement rejected with status code: "));

      Serial.println(statusCode);

    }

  } else {

    Serial.println(F("Connection to server failed."));

  }



  Serial.println(F("Measurement cycle complete."));

}



bool ensureServerConnection() {

  if (sslClient.connected()) {

    return true;

  }



  sslClient.stop();



  if (sslClient.connect(server, port)) {

    sslClient.setTimeout(1500);

    Serial.println(F("Connected to server (TLS encryption active)."));

    return true;

  }



  return false;

}



void connectToWiFi() {

  if (WiFi.status() == WL_NO_MODULE) {

    Serial.println(F("Communication with WiFi module failed!"));

    while (true);

  }



  String fv = WiFi.firmwareVersion();

  if (fv < WIFI_FIRMWARE_LATEST_VERSION) {

    Serial.println(F("Please upgrade the WiFiNINA firmware."));

  }



  unsigned long lastAttemptMs = 0;

  bool firstAttempt = true;



  while (WiFi.status() != WL_CONNECTED) {

    if (firstAttempt || (millis() - lastAttemptMs >= 5000UL)) {

      firstAttempt = false;

      lastAttemptMs = millis();

      Serial.print(F("Attempting to connect to WPA SSID: "));

      Serial.println(ssid);

      status = WiFi.begin(ssid, pass);

      if (status == WL_CONNECTED && USE_WIFI_LOW_POWER_MODE) {

        WiFi.lowPowerMode();

      }

    }

    // Keep rain tip logging responsive while waiting for WiFi association

    logNewRainTips(getSafeTipCount(), millis());

    delay(100);

  }



  if (USE_WIFI_LOW_POWER_MODE) {

    WiFi.lowPowerMode();

  }



  Serial.println(F("Connected to WiFi successfully!"));

  printWiFiStatus();

}



void printWiFiStatus() {

  Serial.print(F("SSID: "));

  Serial.println(WiFi.SSID());



  IPAddress ip = WiFi.localIP();

  Serial.print(F("IP Address: "));

  Serial.println(ip);



  long rssi = WiFi.RSSI();

  Serial.print(F("Signal strength (RSSI): "));

  Serial.print(rssi);

  Serial.println(F(" dBm"));

}

