#include <WiFi.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>
#include <math.h>

// --- Pines Pantalla ---
#define TFT_CS   5
#define TFT_RST  4
#define TFT_DC   2
#define TFT_MOSI 23
#define TFT_SCLK 18

// --- Pines Joystick ---
#define JOY_X 34
#define JOY_Y 35
#define JOY_SW 32

// --- Buzzer Activo (LOW = ON) ---
#define BUZZER_PIN 25

// --- Sensibilidad Joystick ---
#define LOW_ZONE   1200
#define HIGH_ZONE  3000

// --- Colores Doom Slayer ---
#define COLOR_BG       0x0000
#define COLOR_DARK_RED 0x4800
#define COLOR_RED      0xF800
#define COLOR_BLOOD    0x8000
#define COLOR_ORANGE   0xFA20
#define COLOR_WHITE    0xFFFF
#define COLOR_GRAY     0x8410
#define COLOR_GREEN    0x07E0
#define COLOR_YELLOW   0xFFE0
#define COLOR_CYAN     0x07FF

Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;

// --- Máquina de Estados ---
enum EstadoApp { INTRO, LISTA, DETALLE, RADAR, VELOCIDAD, DISPOSITIVOS, CONECTANDO, CONECTADO };
EstadoApp estadoActual = INTRO;

// --- Estructura de Red WiFi ---
struct RedWiFi {
  String ssid;
  int rssi;
  int canal;
  uint8_t mac[6];
  wifi_auth_mode_t auth;
  int dispositivosConectados;
};

// --- Variables Globales ---
int totalRedes = 0, offset = 0, seleccion = 0;
unsigned long lastMove = 0;
int moveDelay = 180;
RedWiFi redesActuales[20];

struct DatosPrueba {
  float pingMs;
  float velocidadBajada;
  float velocidadSubida;
  int dispositivosConectados;
};

DatosPrueba datosPrueba = {0, 0, 0, 0};

// --- Funciones de Sonido ---
void beep(int t) { 
  digitalWrite(BUZZER_PIN, LOW); 
  delay(t); 
  digitalWrite(BUZZER_PIN, HIGH); 
}

void doomMove()   { beep(20); }
void doomSelect() { beep(40); delay(20); beep(60); }
void doomError()  { beep(100); delay(40); beep(120); }
void doomSuccess() { beep(30); delay(15); beep(30); delay(15); beep(40); }

// --- Utilidades ---
String tipoSeguridad(wifi_auth_mode_t tipo) {
  switch(tipo){
    case WIFI_AUTH_OPEN: return "SIN PROTECCION";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    default: return "DESCONOCIDA";
  }
}

String bssidToKey(int idx) {
  uint8_t mac[6];
  WiFi.BSSID(idx, mac);
  char buf[20];
  snprintf(buf, sizeof(buf), "b%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

// --- Función PING Simple ---
int pingHost(IPAddress ip) {
  WiFiClient client;
  unsigned long start = millis();
  
  if (client.connect(ip, 80)) {
    client.stop();
    return (int)(millis() - start);
  }
  return -1;
}

// --- Contar dispositivos rápido ---
int contarDispositivosRed() {
  IPAddress localIP = WiFi.localIP();
  IPAddress subnet = WiFi.subnetMask();
  
  uint32_t ipInt = (uint32_t) localIP;
  uint32_t maskInt = (uint32_t) subnet;
  uint32_t networkInt = ipInt & maskInt;
  uint32_t broadcastInt = networkInt | ~maskInt;
  
  int devicesFound = 0;
  
  for (uint32_t ip = networkInt + 1; ip < broadcastInt && devicesFound < 10; ip++) {
    IPAddress testIP(ip);
    
    int p = pingHost(testIP);
    if (p > 0 && p < 5000) {
      devicesFound++;
    }
    delay(100);
  }
  
  return devicesFound;
}

// --- Dibujar Borde Decorativo Doom ---
void dibujarBordeDoom() {
  tft.drawLine(0, 0, 160, 0, COLOR_RED);
  tft.drawLine(0, 127, 160, 127, COLOR_RED);
  tft.drawLine(0, 0, 0, 127, COLOR_RED);
  tft.drawLine(159, 0, 159, 127, COLOR_RED);
}

// --- Animación de Carga ---
void animarCarga(const char* mensaje) {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  tft.setTextColor(COLOR_RED);
  tft.setTextSize(1);
  tft.setCursor(20, 20);
  tft.print("INICIALIZANDO");
  
  tft.setTextColor(COLOR_BLOOD);
  tft.setCursor(15, 50);
  tft.print(mensaje);
  
  for (int i = 0; i < 3; i++) {
    tft.fillRect(40 + i*15, 80, 10, 10, COLOR_RED);
    delay(200);
  }
  delay(200);
}

// --- Actualizar datos de redes ---
void actualizarRedes() {
  totalRedes = WiFi.scanNetworks();
  for (int i = 0; i < totalRedes && i < 20; i++) {
    redesActuales[i].ssid = WiFi.SSID(i);
    redesActuales[i].rssi = WiFi.RSSI(i);
    redesActuales[i].canal = WiFi.channel(i);
    redesActuales[i].auth = WiFi.encryptionType(i);
    WiFi.BSSID(i, redesActuales[i].mac);
  }
}

// --- PANTALLA LISTA DE REDES CON SCROLL INFINITO ---
void mostrarRedes() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  int y = 18;
  tft.setTextSize(1);
  tft.setTextColor(COLOR_RED);
  tft.setCursor(6, 2);
  tft.print("=== REDES WIFI ===");

  // Barra de Scroll mejorada
  if (totalRedes > 5) {
    int barHeight = (5 > (totalRedes - 5)) ? 100 : (100 * 5 / totalRedes);
    if (barHeight < 10) barHeight = 10;
    int barPos = (offset > 0) ? (100 * offset / (totalRedes - 5)) : 0;
    tft.drawRect(152, 18, 6, 100, COLOR_RED);
    tft.fillRect(152, 18 + barPos, 6, barHeight, COLOR_BLOOD);
  }

  for (int i = offset; i < totalRedes && i < offset + 5; i++) {
    if (i == seleccion) {
      tft.fillRect(2, y - 2, 150, 24, COLOR_DARK_RED);
      tft.drawRect(2, y - 2, 150, 24, COLOR_RED);
    }
    
    tft.setCursor(6, y);
    tft.setTextColor(COLOR_ORANGE);
    tft.print(i + 1); tft.print(". "); 
    
    String s = redesActuales[i].ssid;
    if (s.length() > 14) s = s.substring(0, 14);
    tft.print(s);

    int rssi = redesActuales[i].rssi;
    uint16_t c = (rssi > -60) ? COLOR_GREEN : (rssi > -75 ? COLOR_ORANGE : COLOR_RED);
    int signalWidth = (rssi >= -30) ? 20 : ((rssi <= -100) ? 1 : ((rssi + 100) * 20 / 70));
    tft.fillRect(110, y + 2, signalWidth, 8, c);
    tft.drawRect(110, y + 2, 20, 8, COLOR_GRAY);
    
    y += 26;
  }
  
  tft.setTextColor(COLOR_GRAY);
  tft.setCursor(6, 120);
  tft.printf("Total: %d | Pos: %d", totalRedes, seleccion + 1);
}

// --- PANTALLA DETALLE DE RED ---
void mostrarDetalles() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  tft.setTextSize(1);

  int idx = seleccion;
  String ssid = redesActuales[idx].ssid;
  int rssi = redesActuales[idx].rssi;
  int canal = redesActuales[idx].canal;
  wifi_auth_mode_t auth = redesActuales[idx].auth;
  uint8_t* mac = redesActuales[idx].mac;

  tft.setCursor(6, 2);
  tft.setTextColor(COLOR_RED);
  tft.print("=== RED WIFI ===");

  tft.setCursor(6, 18);
  tft.setTextColor(COLOR_ORANGE);
  if (ssid.length() > 20) ssid = ssid.substring(0, 20);
  tft.printf("RED: %s", ssid.c_str());

  tft.setCursor(6, 32);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("SENIAL: %d dBm", rssi);

  // Mostrar calidad de señal en barras
  int barras = (rssi + 100) / 14;
  if (barras < 1) barras = 1;
  if (barras > 7) barras = 7;
  
  tft.setCursor(90, 32);
  for (int i = 0; i < barras; i++) {
    tft.fillRect(95 + i*6, 38 - i*2, 5, i*2 + 2, COLOR_GREEN);
  }

  tft.setCursor(6, 46);
  tft.setTextColor(COLOR_ORANGE);
  tft.printf("CANAL: %d", canal);

  tft.setCursor(6, 60);
  tft.setTextColor(COLOR_BLOOD);
  String seguridad = tipoSeguridad(auth);
  if (seguridad.length() > 16) seguridad = seguridad.substring(0, 16);
  tft.printf("SEGURIDAD: %s", seguridad.c_str());

  tft.setCursor(6, 74);
  tft.setTextColor(COLOR_GRAY);
  tft.printf("MAC: %02X:%02X:%02X:%02X:%02X:%02X", 
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  // Tipo de banda
  String banda = (canal <= 14) ? "2.4GHz" : "5GHz";
  tft.setCursor(6, 88);
  tft.setTextColor(COLOR_CYAN);
  tft.printf("BANDA: %s", banda.c_str());

  tft.setCursor(6, 110);
  tft.setTextColor(COLOR_GREEN);
  tft.print("[<--] ATRAS [->] RADAR");
  
  tft.setCursor(6, 125);
  tft.setTextColor(COLOR_YELLOW);
  tft.print("[SW] CONECTAR");
}

// --- RADAR MILITAR EN TIEMPO REAL ---
void mostrarRadar() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  tft.setTextSize(1);
  tft.setTextColor(COLOR_RED);
  tft.setCursor(6, 2);
  tft.print("=== RADAR MILITAR ===");

  // Dibujar círculos del radar
  int centerX = 80, centerY = 60;
  int maxRadius = 45;
  
  // Círculos concéntricos
  for (int r = 10; r < maxRadius; r += 15) {
    tft.drawCircle(centerX, centerY, r, COLOR_DARK_RED);
  }
  
  // Líneas de referencia (cruz)
  tft.drawLine(centerX - maxRadius, centerY, centerX + maxRadius, centerY, COLOR_DARK_RED);
  tft.drawLine(centerX, centerY - maxRadius, centerX, centerY + maxRadius, COLOR_DARK_RED);
  
  // Líneas diagonales
  tft.drawLine(centerX - 32, centerY - 32, centerX + 32, centerY + 32, COLOR_DARK_RED);
  tft.drawLine(centerX - 32, centerY + 32, centerX + 32, centerY - 32, COLOR_DARK_RED);

  // Mostrar redes wifi como puntos en el radar
  for (int i = 0; i < totalRedes && i < 20; i++) {
    int rssi = redesActuales[i].rssi;
    
    // Calcular distancia basada en RSSI
    float distancia = (float)(rssi + 100) / 70.0 * maxRadius;
    
    // Ángulo aleatorio pero consistente por BSSID
    uint8_t* mac = redesActuales[i].mac;
    int angulo = (mac[5] * 256 + mac[4]) % 360;
    
    // Calcular posición en el radar
    float rad = angulo * 3.14159 / 180.0;
    int posX = centerX + (int)(cos(rad) * distancia);
    int posY = centerY + (int)(sin(rad) * distancia);
    
    // Color según calidad
    uint16_t color;
    if (rssi > -60) {
      color = COLOR_GREEN;
    } else if (rssi > -75) {
      color = COLOR_ORANGE;
    } else {
      color = COLOR_RED;
    }
    
    // Dibujar red como círculo
    tft.fillCircle(posX, posY, 3, color);
    tft.drawCircle(posX, posY, 3, COLOR_WHITE);
  }

  // Centro (nosotros)
  tft.fillCircle(centerX, centerY, 2, COLOR_YELLOW);
  tft.drawCircle(centerX, centerY, 2, COLOR_WHITE);

  // Información
  tft.setCursor(6, 110);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("Redes: %d", totalRedes);
  
  tft.setCursor(6, 125);
  tft.setTextColor(COLOR_GRAY);
  tft.print("[<--] ATRAS");
}

// --- Test de Velocidad Local ---
void testVelocidadLocal() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  tft.setTextSize(1);
  
  tft.setCursor(6, 2);
  tft.setTextColor(COLOR_RED);
  tft.print("=== TEST VELOCIDAD ===");
  
  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("PING: Midiendo...");

  IPAddress gateway = WiFi.gatewayIP();
  int pingTotal = 0;
  int pingCount = 0;
  
  for (int i = 0; i < 3; i++) {
    int p = pingHost(gateway);
    if (p > 0 && p < 5000) {
      pingTotal += p;
      pingCount++;
    }
    delay(500);
  }
  
  datosPrueba.pingMs = (pingCount > 0) ? (pingTotal / (float)pingCount) : 999;

  tft.fillRect(6, 20, 150, 10, COLOR_BG);
  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("PING: %.0f ms", datosPrueba.pingMs);

  tft.setCursor(6, 35);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("BAJADA: Probando...");
  
  unsigned long startDown = millis();
  unsigned long bytesDown = 0;
  
  WiFiClient client;
  if (client.connect("8.8.8.8", 80)) {
    client.println("GET / HTTP/1.1");
    client.println("Host: 8.8.8.8");
    client.println("Connection: close");
    client.println();
    
    while (client.connected() && millis() - startDown < 3000) {
      if (client.available()) {
        bytesDown += client.read();
      }
    }
    client.stop();
  }
  
  unsigned long timeMsDown = millis() - startDown;
  if (timeMsDown > 100) {
    datosPrueba.velocidadBajada = (bytesDown * 8.0) / (timeMsDown / 1000.0) / 1000;
  } else {
    datosPrueba.velocidadBajada = 0;
  }

  tft.fillRect(6, 35, 150, 10, COLOR_BG);
  tft.setCursor(6, 35);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("BAJADA: %.0f Kbps", datosPrueba.velocidadBajada);

  tft.setCursor(6, 50);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("SUBIDA: Probando...");
  
  unsigned long startUp = millis();
  unsigned long bytesUp = 0;
  WiFiClient clientUp;
  
  if (clientUp.connect("8.8.8.8", 80)) {
    char buffer[512];
    memset(buffer, 'A', sizeof(buffer));
    
    while (millis() - startUp < 3000) {
      if (clientUp.write((uint8_t*)buffer, sizeof(buffer)) > 0) {
        bytesUp += sizeof(buffer);
      }
    }
    clientUp.stop();
  }
  
  unsigned long timeMsUp = millis() - startUp;
  if (timeMsUp > 100) {
    datosPrueba.velocidadSubida = (bytesUp * 8.0) / (timeMsUp / 1000.0) / 1000;
  } else {
    datosPrueba.velocidadSubida = 0;
  }

  tft.fillRect(6, 50, 150, 10, COLOR_BG);
  tft.setCursor(6, 50);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("SUBIDA: %.0f Kbps", datosPrueba.velocidadSubida);

  doomSuccess();
  delay(2000);
}

// --- Contar Dispositivos Conectados ---
int contarDispositivosConectados() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  tft.setCursor(6, 2);
  tft.setTextColor(COLOR_RED);
  tft.print("=== ESCANEO DISPOSITIVOS ===");
  
  tft.setCursor(6, 25);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("Escaneando red...");

  int devicesFound = 0;
  IPAddress localIP = WiFi.localIP();
  IPAddress subnet = WiFi.subnetMask();
  
  uint32_t ipInt = (uint32_t) localIP;
  uint32_t maskInt = (uint32_t) subnet;
  uint32_t networkInt = ipInt & maskInt;
  uint32_t broadcastInt = networkInt | ~maskInt;
  
  tft.fillRect(6, 40, 150, 70, COLOR_BG);
  tft.setTextColor(COLOR_GRAY);
  int yPos = 40;
  int count = 0;

  for (uint32_t ip = networkInt + 1; ip < broadcastInt && count < 6; ip++) {
    IPAddress testIP(ip);
    
    int p = pingHost(testIP);
    if (p > 0 && p < 5000) {
      devicesFound++;
      
      tft.setCursor(6, yPos);
      tft.setTextColor(COLOR_GREEN);
      char ipStr[20];
      sprintf(ipStr, "%d.%d.%d.%d", 
              testIP[0], testIP[1], testIP[2], testIP[3]);
      tft.print(ipStr);
      
      yPos += 12;
      count++;
    }
    delay(200);
  }

  tft.setCursor(6, 115);
  tft.setTextColor(COLOR_ORANGE);
  tft.printf("DISPOSITIVOS: %d", devicesFound);
  
  datosPrueba.dispositivosConectados = devicesFound;
  doomSuccess();
  delay(2000);
  
  return devicesFound;
}

// --- Pantalla de Velocidad ---
void mostrarVelocidad() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  tft.setTextSize(1);

  tft.setCursor(6, 2);
  tft.setTextColor(COLOR_RED);
  tft.print("=== VELOCIDAD RED ===");

  tft.setCursor(6, 22);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("PING:");
  tft.setCursor(50, 22);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%.0f ms", datosPrueba.pingMs);

  tft.setCursor(6, 40);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("BAJADA:");
  tft.setCursor(50, 40);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%.0f Kbps", datosPrueba.velocidadBajada);

  tft.setCursor(6, 58);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("SUBIDA:");
  tft.setCursor(50, 58);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%.0f Kbps", datosPrueba.velocidadSubida);

  tft.setCursor(6, 76);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("DISPOSITIVOS:");
  tft.setCursor(100, 76);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%d", datosPrueba.dispositivosConectados);

  tft.setCursor(6, 94);
  tft.setTextColor(COLOR_RED);
  tft.print("CALIDAD:");
  
  String calidad = "EXCELENTE";
  uint16_t colorCalidad = COLOR_GREEN;
  
  if (datosPrueba.pingMs > 100) {
    calidad = "POBRE";
    colorCalidad = COLOR_RED;
  } else if (datosPrueba.pingMs > 50) {
    calidad = "REGULAR";
    colorCalidad = COLOR_ORANGE;
  }
  
  tft.setCursor(70, 94);
  tft.setTextColor(colorCalidad);
  tft.print(calidad.c_str());

  tft.setCursor(6, 125);
  tft.setTextColor(COLOR_GRAY);
  tft.print("[<--] ATRAS [SW] RE-TEST");
}

// --- Pantalla de Dispositivos ---
void mostrarDispositivos() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  tft.setTextSize(1);

  tft.setCursor(6, 2);
  tft.setTextColor(COLOR_RED);
  tft.print("=== DISPOSITIVOS ===");

  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_ORANGE);
  tft.printf("TOTAL: %d", datosPrueba.dispositivosConectados);

  tft.setCursor(6, 38);
  tft.setTextColor(COLOR_YELLOW);
  tft.print("IPs DETECTADAS:");

  IPAddress localIP = WiFi.localIP();
  IPAddress subnet = WiFi.subnetMask();
  
  uint32_t ipInt = (uint32_t) localIP;
  uint32_t maskInt = (uint32_t) subnet;
  uint32_t networkInt = ipInt & maskInt;
  
  tft.setCursor(6, 52);
  tft.setTextColor(COLOR_GRAY);
  tft.printf("Red: %d.%d.%d.0/24", 
             networkInt & 0xFF, 
             (networkInt >> 8) & 0xFF, 
             (networkInt >> 16) & 0xFF);

  tft.setCursor(6, 125);
  tft.setTextColor(COLOR_GRAY);
  tft.print("[<--] ATRAS");
}

// --- Conectar a Red WiFi ---
void conectarYMostrar(String ssidNet) {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_RED);
  tft.print("CONECTANDO...");
  
  WiFi.disconnect();
  WiFi.begin(ssidNet.c_str(), ""); // Sin contraseña

  int intentos = 0;
  int dots = 0;
  while (WiFi.status() != WL_CONNECTED && intentos < 20) {
    delay(500);
    tft.setTextColor(COLOR_ORANGE);
    tft.print(".");
    dots++;
    if (dots > 15) {
      tft.fillRect(60, 20, 100, 10, COLOR_BG);
      dots = 0;
    }
    intentos++;
  }

  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  if (WiFi.status() == WL_CONNECTED) {
    doomSuccess();
    
    tft.setCursor(6, 10);
    tft.setTextColor(COLOR_GREEN);
    tft.print("CONECTADO!");
    
    tft.setCursor(6, 28);
    tft.setTextColor(COLOR_ORANGE);
    tft.print("IP: ");
    tft.setTextColor(COLOR_WHITE);
    tft.print(WiFi.localIP());
    
    tft.setCursor(6, 42);
    tft.setTextColor(COLOR_ORANGE);
    tft.print("MASCARA: ");
    tft.setTextColor(COLOR_WHITE);
    tft.print(WiFi.subnetMask());
    
    tft.setCursor(6, 56);
    tft.setTextColor(COLOR_ORANGE);
    tft.print("GATEWAY: ");
    tft.setTextColor(COLOR_WHITE);
    tft.print(WiFi.gatewayIP());
    
    tft.setCursor(6, 125);
    tft.setTextColor(COLOR_GREEN);
    tft.print("[SW] CONTINUAR");
    
    estadoActual = CONECTADO;
  } else {
    doomError();
    tft.setCursor(6, 30);
    tft.setTextColor(COLOR_RED);
    tft.print("CONEXION FALLIDA!");
    
    tft.setCursor(6, 50);
    tft.setTextColor(COLOR_ORANGE);
    tft.print("Red requiere clave");
    
    tft.setCursor(6, 125);
    tft.setTextColor(COLOR_GREEN);
    tft.print("[SW] VOLVER");
  }
  
  while(digitalRead(JOY_SW) != LOW) { delay(10); }
  doomMove();
  
  estadoActual = LISTA;
  mostrarRedes();
}

// --- Pantalla de Intro ---
void mostrarIntro() {
  tft.fillScreen(COLOR_BG);
  
  for (int i = 0; i < 3; i++) {
    tft.drawRect(i, i, 160 - (i*2), 128 - (i*2), COLOR_RED);
  }
  
  tft.setTextSize(2);
  tft.setTextColor(COLOR_RED);
  tft.setCursor(15, 15);
  tft.print("DOOM");
  
  tft.setTextSize(1);
  tft.setTextColor(COLOR_BLOOD);
  tft.setCursor(20, 40);
  tft.print("WIFI SCANNER");
  
  tft.setTextSize(1);
  tft.setTextColor(COLOR_ORANGE);
  tft.setCursor(10, 65);
  tft.print("Analizador de Redes");
  tft.setCursor(15, 75);
  tft.print("Radar Militar en Vivo");
  
  tft.setTextColor(COLOR_GREEN);
  tft.setCursor(20, 105);
  tft.print("[INICIAR]");
  
  delay(500);
}

void setup() {
  Serial.begin(115200);
  delay(100);
  
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.initR(INITR_BLACKTAB);
  tft.setRotation(1);
  
  pinMode(JOY_SW, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, HIGH);

  prefs.begin("wifiCreds", false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  mostrarIntro();
  delay(2000);
  
  animarCarga("Escaneando...");
  actualizarRedes();
  estadoActual = LISTA;
  mostrarRedes();
}

void loop() {
  int x = analogRead(JOY_X);
  int y = analogRead(JOY_Y);
  bool sw = !digitalRead(JOY_SW);

  switch (estadoActual) {
    case LISTA:
      if (millis() - lastMove > moveDelay) {
        if (y < LOW_ZONE && seleccion > 0) {
          seleccion--;
          if (seleccion < offset) offset--;
          doomMove();
          mostrarRedes();
          lastMove = millis();
        }
        if (y > HIGH_ZONE && seleccion < totalRedes - 1) {
          seleccion++;
          if (seleccion >= offset + 5) offset++;
          doomMove();
          mostrarRedes();
          lastMove = millis();
        }
      }
      
      if (x < LOW_ZONE) {
        doomSelect();
        estadoActual = DETALLE;
        mostrarDetalles();
        delay(250);
      }
      
      if (x > HIGH_ZONE) {
        doomSelect();
        animarCarga("Escaneando...");
        actualizarRedes();
        mostrarRedes();
        delay(250);
      }
      
      if (sw) {
        doomError();
        mostrarRadar();
        estadoActual = RADAR;
        delay(250);
      }
      break;

    case DETALLE:
      if (x < LOW_ZONE) {
        doomMove();
        estadoActual = LISTA;
        mostrarRedes();
        delay(250);
      }
      
      if (x > HIGH_ZONE) {
        doomSelect();
        mostrarRadar();
        estadoActual = RADAR;
        delay(250);
      }
      
      if (sw) {
        doomSelect();
        String ssidNet = redesActuales[seleccion].ssid;
        conectarYMostrar(ssidNet);
      }
      break;

    case RADAR:
      if (x < LOW_ZONE) {
        doomMove();
        estadoActual = DETALLE;
        mostrarDetalles();
        delay(250);
      }
      
      if (sw) {
        doomSelect();
        mostrarRadar();
        delay(250);
      }
      break;

    case VELOCIDAD:
      if (x < LOW_ZONE) {
        doomMove();
        estadoActual = DETALLE;
        mostrarDetalles();
        delay(250);
      }
      
      if (sw) {
        doomSelect();
        testVelocidadLocal();
        contarDispositivosConectados();
        mostrarVelocidad();
        delay(250);
      }
      break;

    case DISPOSITIVOS:
      if (x < LOW_ZONE) {
        doomMove();
        estadoActual = VELOCIDAD;
        mostrarVelocidad();
        delay(250);
      }
      break;

    case CONECTADO:
      if (sw) {
        doomMove();
        WiFi.disconnect();
        estadoActual = LISTA;
        actualizarRedes();
        mostrarRedes();
        delay(250);
      }
      break;
  }

  delay(50);
}
