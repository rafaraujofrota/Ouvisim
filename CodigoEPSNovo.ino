#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <time.h>
#include <driver/i2s.h> // Driver do Microfone ( Não usado )
#include <WebSocketsClient.h> // Usado parar pegar dados do microfone do computador
#include <arduinoFFT.h>

// Pinos
#define LED 2
#define LCD_SDA 21
#define LCD_SCK 22
#define VIBRADOR 23
#define MIC_SCK 26
#define MIC_WS 25
#define MIC_SD 32

// Parametros
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define LCD_ADRESS 0x3C

#define SAMPLE_BUFFER_SIZE 1024
#define SAMPLE_RATE 16000
#define MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_LEFT
#define FFT_SIZE 4096
#define BAND_SIZE 16


// Structs
struct soundSignature {
    const char* name;
    int dangerLevel; // Não utilizado ( Seria usado para alterar a potência da vibração, mas o componente não suporta isso )
    float fft[BAND_SIZE];
};

// Variaveis 
int32_t soundData[SAMPLE_BUFFER_SIZE]; // Não usada
size_t bytesRead; // Não usada

volatile int volume = 0;
bool bigSoundDetected = false;

int16_t currentSamples[FFT_SIZE]; 
int currentSampleIndex = 0;
bool readyToCheck = false;

double vReal[FFT_SIZE];
double vImag[FFT_SIZE];

bool dangerousSoundDetected = false;
bool isWarningActive = false;
soundSignature dangerousSound;

// Objetos
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
WebSocketsClient webSocket;
struct tm timeInfo;
ArduinoFFT<double> FFT(vReal, vImag, FFT_SIZE, SAMPLE_RATE);

// soundSignature explosion = {"Explosao", 10, {0.55880016, 0.397932, 0.28904855, 0.14047867, 0.20634581, 0.218484, 0.37232077, 0.26343396, 0.24043223, 0.17516094, 0.14565293, 0.0933322, 0.07270393, 0.05590157, 0.03081388} };
soundSignature car = {"Buzina", 5, {0.00096, 0.01434, 0.93922, 0.06212, 0.25434, 0.08838, 0.20307, 0.00602, 0.00303, 0.00304, 0.00323, 0.00192, 0, 0, 0} };
soundSignature siren = {"Sirene", 5, {0.00009, 0.00009, 0.00021, 0.00034, 0.01161, 0.94656, 0.3222, 0.00812, 0.00134, 0.00204, 0.0002, 0.00022, 0.00006, 0.00003, 0.00003} };
soundSignature glass = {"Vidro", 8, {0.01056, 0.00245, 0.01028, 0.0079,  0.02089, 0.01138, 0.0408,  0.1602,  0.25894, 0.47578, 0.57239, 0.43786, 0.31628, 0.20719, 0.12686} };
soundSignature metalPipe = {"Metal", 8, {0.1631, 0.18271, 0.17897, 0.14779, 0.11935, 0.84307, 0.33065, 0.2425, 0.16489, 0.19405, 0.1509, 0.06194, 0.06511, 0.09314, 0.02653} };
soundSignature fireAlarm = {"Incendio", 8, {0.00011, 0.0002, 0.00289, 0.03001, 0.00931, 0.17165, 0.95508, 0.23659, 0.01765, 0.03009, 0.0123, 0.00358, 0.00128, 0.00061, 0.00002} };
soundSignature availableSounds[] = { car, siren, glass, metalPipe, fireAlarm };
const int bandLimits[BAND_SIZE + 1] = { 80, 160, 300, 500, 650, 900, 1200, 1800, 2500, 3200, 4000, 4800, 5600, 6400, 7200, 8000 };

// Configurações do Microfone Próprio ( Não usado )
i2s_config_t i2sConfig = {
  .mode = (i2s_mode_t) (I2S_MODE_MASTER | I2S_MODE_RX),
  .sample_rate = SAMPLE_RATE,
  .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
  .channel_format = MIC_CHANNEL,
  .communication_format = I2S_COMM_FORMAT_STAND_I2S,
  .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
  .dma_buf_count = 4,
  .dma_buf_len = SAMPLE_BUFFER_SIZE,
  .use_apll = false,
  .tx_desc_auto_clear = false
};

// Configurações do Microfone Próprio ( Não usado )
i2s_pin_config_t i2sMicPins = {
  .bck_io_num = MIC_SCK,
  .ws_io_num = MIC_WS,
  .data_out_num = I2S_PIN_NO_CHANGE,
  .data_in_num = MIC_SD
};

// Setup
void setupLCD() {
  Wire.begin(LCD_SDA, LCD_SCK);

  if (!display.begin(SSD1306_SWITCHCAPVCC, LCD_ADRESS)) {
    Serial.println("Erro ao iniciar OLED");
    while (true);
  }

  display.clearDisplay();
  display.setTextSize(2);      
  display.setTextColor(WHITE);   
  display.display();
}

void setupTime() {
  WiFi.begin("Nome Rede", "Senha Rede");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }

  configTime(-3 * 3600, 0, "pool.ntp.org");
}

void setup() {
  Serial.begin(115200);
  setupLCD();
  setupTime();
  pinMode(VIBRADOR, OUTPUT);

  // Configurar Microfone Próprio ( Não usado)
  i2s_driver_install(I2S_NUM_0, &i2sConfig, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &i2sMicPins);

  // Pegar microfone do Computador
  webSocket.begin("192.168.0.5", 8080, "/");
  webSocket.onEvent(onWebSocketEvent);

  // Colocar as Tasks Aqui
  xTaskCreate(vibrationTask, "Vibration Task", 2048, NULL, 1, NULL);
  xTaskCreate(checkSoundTask, "Check Sound", 8192, NULL, 1, NULL);
  xTaskCreate(warningTask, "Display Warning", 2048, NULL, 1, NULL);
}

// Funções
void drawDefaultScreen(tm timeInfo, int volume) {
  char timeString[10];
  display.clearDisplay();
  display.setCursor(16, 24);

  sprintf(timeString, "%02d:%02d:%02d", timeInfo.tm_hour, timeInfo.tm_min, timeInfo.tm_sec);
  display.print(timeString);

  int barWidth = map(volume, 0, 5000, 0, 128); // Testar valores melhores para o máximo, botei 5000; silêncio = 200

  if (barWidth > 128) barWidth = 128;
  if (barWidth < 0) barWidth = 0;

  display.fillRect(0, 54, barWidth, 10, WHITE);

  display.display();
}

void drawWarningScreen(soundSignature* sound) {
  display.clearDisplay();
  display.setCursor(16, 24);

  display.print(sound->name);

  display.display();
}

void vibrate(bool enabled) {
  if(enabled) digitalWrite(VIBRADOR, HIGH);
  else digitalWrite(VIBRADOR, LOW);
}

void onWebSocketEvent(WStype_t type, uint8_t * payload, size_t length) {
  if (type == WStype_BIN) {
    int samplesCount = length / 2;

    int16_t* samples = (int16_t*) payload;
    
    int64_t sum = 0;

    for (int i = 0; i < samplesCount; i++) {
      if((currentSampleIndex < FFT_SIZE) && !readyToCheck) {
        currentSamples[currentSampleIndex] = samples[i];
        currentSampleIndex++;

        if(currentSampleIndex == FFT_SIZE) {
          currentSampleIndex = 0;
          readyToCheck = true;
        }
      }

      int32_t v = (int32_t) samples[i];
      sum +=  v * v;
    }

    int rms = sqrt(sum / samplesCount);

    volume = rms;
    // Serial.print("Volume: ");
    // Serial.println(rms);
  }
}

float checkSimilarity(const float* a, const float* b, int size) {
    float dot = 0;
    float normA = 0;
    float normB = 0;

    for (int i = 0; i < size; i++) {
        // Adicionar um peso logaritmo ( os primeiros valores valem menos )
        float w = logf(i + 2.0f);

        float va = a[i] * w;
        float vb = b[i] * w;


        dot += va * vb;
        normA += va * va;
        normB += vb * vb;
    }

    return dot / (sqrt(normA) * sqrt(normB));
}

void calculateFFT(const int16_t* samples, float bands[BAND_SIZE]) {
  for (int i = 0; i < FFT_SIZE; i++) {
    vReal[i] = (double) samples[i];
    vImag[i] = 0;
  }

  // Remove offset DC
  double mean = 0;

  for (int i = 0; i < FFT_SIZE; i++) {
    mean += vReal[i];
  }

  mean /= FFT_SIZE;

  for (int i = 0; i < FFT_SIZE; i++) {
    vReal[i] -= mean;
  }
  
  // Calcula FFT
  FFT.windowing(FFTWindow::Hamming, FFTDirection::Forward);
  FFT.compute(FFTDirection::Forward);
  FFT.complexToMagnitude();

  // Limpa Bandas
  for (int i = 0; i < BAND_SIZE; i++) {
    bands[i] = 0;
  }

  // Calcular Bandas
  for (int i = 1; i < FFT_SIZE / 2; i++) {
    float freq = ( (float) i * SAMPLE_RATE) / FFT_SIZE;
    float mag = vReal[i];

    for (int b = 0; b < BAND_SIZE; b++) {
      if (freq >= bandLimits[b] && freq < bandLimits[b + 1]) {
        bands[b] += mag * mag;
        break;
      }
    }
  }

  // Normaliza
  float norm = 0;

  for (int i = 0; i < BAND_SIZE; i++) {
    norm += bands[i] * bands[i];
  }

  norm = sqrt(norm);

  if (norm > 0) {
    for (int i = 0; i < BAND_SIZE; i++) {
      bands[i] /= norm;
    }
  }

}

// Tasks
void vibrationTask(void* pvParameters) {
  unsigned long vibrateStart = 0;
  bool isVibrating = false;

  while(true) {
    if(bigSoundDetected) {
      bigSoundDetected = false;
      isVibrating = true;
      vibrate(true);
      vibrateStart = millis();
    }

    if(isVibrating && millis() - vibrateStart >= 1000) {
      vibrate(false);
      isVibrating = false;
    }

    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

void checkSoundTask(void* pvParameters) {
  float currentFFT[BAND_SIZE];

  while(true) {
    if(readyToCheck) {
      calculateFFT(currentSamples, currentFFT);

      // Mostrar Resultado FFT

      // for(int i = 0; i < BAND_SIZE; i++) {
      //   Serial.print(currentFFT[i]);
      //   Serial.print(", ");
      // }
      // Serial.println(" ");

      float bestScore = 0;
      soundSignature* bestMatch = nullptr;

      for (int i = 0; i < sizeof(availableSounds) / sizeof(soundSignature); i++) {
        float score = checkSimilarity(currentFFT, availableSounds[i].fft, BAND_SIZE);

        if (score > bestScore) {
          bestScore = score;
          bestMatch = &availableSounds[i];
        }
      }

      if (bestMatch != nullptr) {
        // Serial.print("Som detectado: ");
        // Serial.println(bestMatch->name);

        // Serial.print("Similaridade: ");
        // Serial.println(bestScore);

        // Serial.print("Perigo: ");
        // Serial.println(bestMatch->dangerLevel);

        if(bestScore >= 0.75 && volume > 400) {
          dangerousSound = *bestMatch;
          dangerousSoundDetected = true;
          bigSoundDetected = true;
          Serial.println(dangerousSound.name);
        }
      }

      readyToCheck = false;
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

void warningTask(void* pvParameters) {
  unsigned long warningStart = 0;

  while(true) {
    if(dangerousSoundDetected) {
      dangerousSoundDetected = false;
      isWarningActive = true;
      warningStart = millis();
    }

    if(isWarningActive && millis() - warningStart >= 5000) {
      isWarningActive = false;
    }

    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

///////////////////////

void loop() {
  webSocket.loop();

  if(volume > 10000) bigSoundDetected = true; 

  if(isWarningActive) {
    drawWarningScreen(&dangerousSound);
  } else if(getLocalTime(&timeInfo) && !isWarningActive) {
    drawDefaultScreen(timeInfo, volume);
  }

  // Ler dados Microfone ( Comentado pq o Microfone que compramos nao presta )

  // i2s_read(I2S_NUM_0, soundData, sizeof(soundData), &bytesRead, portMAX_DELAY);
  // int samplesRead = bytesRead / sizeof(int32_t);
}
