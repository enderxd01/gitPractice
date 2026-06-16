#include <WiFi.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>
#include <esp_wifi.h>
#include <lwip/icmp.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>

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

// --- Colores Doom Slayer (Rojo Oscuro y Negro) ---
#define COLOR_BG       0x0000  // Negro puro
#define COLOR_DARK_RED 0x4800  // Rojo oscuro
#define COLOR_RED      0xF800  // Rojo brillante
#define COLOR_BLOOD    0x8000  // Rojo sangre
#define COLOR_ORANGE   0xFA20  // Naranja rojo
#define COLOR_WHITE    0xFFFF  // Blanco
#define COLOR_GRAY     0x8410  // Gris oscuro
#define COLOR_GREEN    0x07E0  // Verde
#define COLOR_YELLOW   0xFFE0  // Amarillo

Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;

// --- Máquina de Estados ---
enum EstadoApp { INTRO, LISTA, DETALLE, VELOCIDAD, DISPOSITIVOS, CONECTANDO, CONECTADO };
EstadoApp estadoActual = INTRO;

// --- Variables Globales ---
int totalRedes = 0, offset = 0, seleccion = 0;
unsigned long lastMove = 0;
int moveDelay = 180;
int vistaDetalle = 0;
float velocidadBajada = 0, velocidadSubida = 0;
int dispositivosConectados = 0;

// --- Estructura para almacenar datos de pruebas ---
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
  static int seq = 0;
  static uint16_t id = rand();
  
  int sock = socket(AF_INET, SOCK_RAW, IP_PROTO_ICMP);
  if (sock < 0) return -1;
  
  struct sockaddr_in to;
  to.sin_len = sizeof(to);
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = ip;
  
  struct icmp_echo_hdr *iecho = (struct icmp_echo_hdr *) malloc(56 + ICMP_HDR_LEN);
  if (!iecho) {
    close(sock);
    return -1;
  }
  
  iecho->type = ICMP_ECHO;
  iecho->code = 0;
  iecho->chksum = 0;
  iecho->id = id;
  iecho->seqno = htons(seq++);
  iecho->_ttl = 0;
  
  unsigned long start = millis();
  int err = sendto(sock, iecho, 56 + ICMP_HDR_LEN, 0, (struct sockaddr*) &to, sizeof(to));
  
  if (err > 0) {
    struct sockaddr_in from;
    socklen_t fromlen = sizeof(from);
    
    int maxwait = 3000;
    struct timeval tv;
    tv.tv_sec = maxwait / 1000;
    tv.tv_usec = (maxwait % 1000) * 1000;
    
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    
    int len = recvfrom(sock, iecho, 56 + ICMP_HDR_LEN, 0, (struct sockaddr*) &from, &fromlen);
    
    if (len >= 12) {
      return (int)(millis() - start);
    }
  }
  
  close(sock);
  free(iecho);
  return -1;
}

// --- Dibujar Borde Decorativo Doom ---
void dibujarBordeDoom() {
  tft.drawLine(0, 0, 160, 0, COLOR_RED);
  tft.drawLine(0, 127, 160, 127, COLOR_RED);
  tft.drawLine(0, 0, 0, 127, COLOR_RED);
  tft.drawLine(159, 0, 159, 127, COLOR_RED);
}

// --- Animación de Carga tipo Doom ---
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

// --- Pantalla Principal - Lista de Redes ---
void mostrarRedes() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  int y = 18;
  tft.setTextSize(1);
  tft.setTextColor(COLOR_RED);
  tft.setCursor(6, 2);
  tft.print("=== REDES WIFI ===");

  // Barra de Scroll - CORREGIDO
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
    
    String s = WiFi.SSID(i);
    if (s.length() > 14) s = s.substring(0, 14);
    tft.print(s);

    int rssi = WiFi.RSSI(i);
    uint16_t c = (rssi > -60) ? COLOR_GREEN : (rssi > -75 ? COLOR_ORANGE : COLOR_RED);
    int signalWidth = (rssi >= -30) ? 20 : ((rssi <= -100) ? 1 : ((rssi + 100) * 20 / 70));
    tft.fillRect(110, y + 2, signalWidth, 8, c);
    tft.drawRect(110, y + 2, 20, 8, COLOR_GRAY);
    
    y += 26;
  }
  
  tft.setTextColor(COLOR_GRAY);
  tft.setCursor(6, 120);
  tft.printf("Total: %d", totalRedes);
}

// --- Pantalla de Información de Red ---
void mostrarDetalles() {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  tft.setTextSize(1);

  String ssid = WiFi.SSID(seleccion);
  int rssi = WiFi.RSSI(seleccion);
  int canal = WiFi.channel(seleccion);
  wifi_auth_mode_t auth = WiFi.encryptionType(seleccion);
  uint8_t mac[6];
  WiFi.BSSID(seleccion, mac);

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

  String savedPass = prefs.getString(bssidToKey(seleccion).c_str(), "");
  tft.setCursor(6, 88);
  tft.setTextColor(COLOR_ORANGE);
  if (savedPass.length() > 0) {
    tft.printf("CLAVE: %s", savedPass.c_str());
  } else {
    tft.setTextColor(COLOR_RED);
    tft.print("CLAVE: NO GUARDADA");
  }

  tft.setCursor(6, 110);
  tft.setTextColor(COLOR_GREEN);
  tft.print("[->] VELOCIDAD");
  
  tft.setCursor(6, 125);
  tft.setTextColor(COLOR_GREEN);
  tft.print("[SW] CONECTAR");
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
  
  for (int i = 0; i < 4; i++) {
    int p = pingHost(gateway);
    if (p > 0) {
      pingTotal += p;
      pingCount++;
    }
    delay(300);
  }
  
  datosPrueba.pingMs = (pingCount > 0) ? (pingTotal / (float)pingCount) : 999;

  tft.fillRect(6, 20, 150, 10, COLOR_BG);
  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("PING: %.1f ms", datosPrueba.pingMs);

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
    
    while (client.connected() && millis() - startDown < 2000) {
      if (client.available()) {
        bytesDown += client.read();
      }
    }
    client.stop();
  }
  
  unsigned long timeMsDown = millis() - startDown;
  if (timeMsDown > 0) {
    datosPrueba.velocidadBajada = (bytesDown * 8.0) / (timeMsDown / 1000.0) / 1000;
  }

  tft.fillRect(6, 35, 150, 10, COLOR_BG);
  tft.setCursor(6, 35);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("BAJADA: %.1f Kbps", datosPrueba.velocidadBajada);

  tft.setCursor(6, 50);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("SUBIDA: Probando...");
  
  unsigned long startUp = millis();
  unsigned long bytesUp = 0;
  WiFiClient clientUp;
  
  if (clientUp.connect("8.8.8.8", 80)) {
    char buffer[256];
    memset(buffer, 'A', sizeof(buffer));
    
    while (millis() - startUp < 2000) {
      clientUp.write((uint8_t*)buffer, sizeof(buffer));
      bytesUp += sizeof(buffer);
    }
    clientUp.stop();
  }
  
  unsigned long timeMsUp = millis() - startUp;
  datosPrueba.velocidadSubida = (bytesUp > 0 && timeMsUp > 0) ? 
    ((bytesUp * 8.0) / (timeMsUp / 1000.0) / 1000) : 0;

  tft.fillRect(6, 50, 150, 10, COLOR_BG);
  tft.setCursor(6, 50);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("SUBIDA: %.1f Kbps", datosPrueba.velocidadSubida);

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
    if (p > 0) {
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
    delay(150);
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
  tft.printf("%.1f ms", datosPrueba.pingMs);

  tft.setCursor(6, 40);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("BAJADA:");
  tft.setCursor(50, 40);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%.1f Kbps", datosPrueba.velocidadBajada);

  tft.setCursor(6, 58);
  tft.setTextColor(COLOR_ORANGE);
  tft.print("SUBIDA:");
  tft.setCursor(50, 58);
  tft.setTextColor(COLOR_GREEN);
  tft.printf("%.1f Kbps", datosPrueba.velocidadSubida);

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
void conectarYMostrar(String ssidNet, String pass) {
  tft.fillScreen(COLOR_BG);
  dibujarBordeDoom();
  
  tft.setCursor(6, 20);
  tft.setTextColor(COLOR_RED);
  tft.print("CONECTANDO...");
  
  WiFi.disconnect();
  WiFi.begin(ssidNet.c_str(), pass.c_str());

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
    prefs.putString(bssidToKey(seleccion).c_str(), pass);
    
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
    
    if (pass.length() == 0) {
      tft.setCursor(6, 50);
      tft.setTextColor(COLOR_ORANGE);
      tft.print("Red requiere clave");
    } else {
      tft.setCursor(6, 50);
      tft.setTextColor(COLOR_ORANGE);
      tft.print("Clave incorrecta");
    }
    
    tft.setCursor(6, 125);
    tft.setTextColor(COLOR_GREEN);
    tft.print("[SW] VOLVER");
  }
  
  while(digitalRead(JOY_SW) != LOW) { delay(10); }
  doomMove();
  
  if (WiFi.status() == WL_CONNECTED) {
    estadoActual = LISTA;
    mostrarRedes();
  } else {
    estadoActual = LISTA;
    mostrarRedes();
  }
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
  tft.print("Velocidad & Senial");
  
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
  totalRedes = WiFi.scanNetworks();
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
      
      if (x > HIGH_ZONE) {
        doomSelect();
        estadoActual = DETALLE;
        mostrarDetalles();
        delay(250);
      }
      
      if (sw) {
        doomError();
        animarCarga("Refrescando...");
        totalRedes = WiFi.scanNetworks();
        seleccion = 0;
        offset = 0;
        mostrarRedes();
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
        testVelocidadLocal();
        contarDispositivosConectados();
        mostrarVelocidad();
        estadoActual = VELOCIDAD;
        delay(250);
      }
      
      if (sw) {
        doomSelect();
        String ssidNet = WiFi.SSID(seleccion);
        String saved = prefs.getString(bssidToKey(seleccion).c_str(), "");
        conectarYMostrar(ssidNet, saved);
      }
      break;

    case VELOCIDAD:
      if (x < LOW_ZONE) {
        doomMove();
        estadoActual = DETALLE;
        mostrarDetalles();
        delay(250);
      }
      
      if (y < LOW_ZONE) {
        doomMove();
        mostrarDispositivos();
        estadoActual = DISPOSITIVOS;
        delay(250);
      }
      
      if (y > HIGH_ZONE) {
        doomMove();
        testVelocidadLocal();
        contarDispositivosConectados();
        mostrarVelocidad();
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
        mostrarVelocidad();
        estadoActual = VELOCIDAD;
        delay(250);
      }
      break;

    case CONECTADO:
      if (sw) {
        doomMove();
        WiFi.disconnect();
        estadoActual = LISTA;
        mostrarRedes();
        delay(250);
      }
      break;
  }

  delay(50);
}
