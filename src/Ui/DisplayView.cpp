#include "DisplayView.h"

#include <Wire.h>
#include <string.h>
#include "AppConfig.h"

// =====================================================================
// Constantes geométricas da pauta musical e da barra de cents.
// ---------------------------------------------------------------------
// Centralizamos esses "números mágicos" em um só lugar para ficar fácil
// reposicionar elementos sem caçar literais espalhadas pelo código.
// =====================================================================
namespace {
  // ---- Pauta (5 linhas horizontais) ---------------------------------
  constexpr int kStaffLeftX        = 58;   // X onde a pauta começa.
  constexpr int kStaffRightX       = 126;  // X onde a pauta termina.
  constexpr int kStaffTopLineY     = 20;   // Y da 1ª (mais alta) linha da pauta.
  constexpr int kStaffLineGap      = 6;    // Espaçamento entre as 5 linhas.
  constexpr int kStaffNoteX        = 103;  // X onde desenhamos a "bolinha" da nota.

  // Y da última (mais baixa) linha da pauta. = topo + 4 * espaçamento.
  constexpr int kStaffBottomLineY  = kStaffTopLineY + (4 * kStaffLineGap);

  // Faixas verticais úteis (pixels) para os "ledger lines" (linhas
  // suplementares acima/abaixo da pauta).
  constexpr int kStaffYUpperLimit  = 14; // a partir daqui, força nota para uma oitava acima.
  constexpr int kStaffYLowerLimit  = 53; // a partir daqui, força nota para uma oitava abaixo.

  // ---- Barra de "cents" no rodapé -----------------------------------
  constexpr int kBarX      = 8;
  constexpr int kBarY      = 54;
  constexpr int kBarWidth  = 112;
  constexpr int kBarHeight = 8;
  constexpr int kBarMaxCents = 50; // saturação visual: -50..+50 cents.

  // ---- Indicador de "ouvindo" (barra de nível) -----------------------
  // O nível é convertido a partir do RMS. Cada "unidade" da barra
  // corresponde a 25.000 unidades de RMS bruto.
  constexpr float kListeningRmsPerLevel = 25000.0f;
  constexpr int   kListeningMaxLevel    = 46;     // largura útil da barra.
}

// =====================================================================
// Construtor: apenas configura o tamanho do display.
// O I2C e a inicialização real ficam em begin().
// =====================================================================
DisplayView::DisplayView()
  : display(AppConfig::DisplayWidth, AppConfig::DisplayHeight, &Wire, -1) {
}

// =====================================================================
// DisplayView::begin
// ---------------------------------------------------------------------
// Liga o I2C nos pinos certos e inicializa o controlador SSD1306.
// O parâmetro SSD1306_SWITCHCAPVCC liga a bomba de carga interna do
// próprio chip — necessário em quase todos os módulos OLED comuns.
// =====================================================================
bool DisplayView::begin() {
  Wire.begin(AppConfig::DisplaySdaPin, AppConfig::DisplaySclPin);
  return display.begin(SSD1306_SWITCHCAPVCC, AppConfig::DisplayAddress);
}

// =====================================================================
// DisplayView::showBoot
// ---------------------------------------------------------------------
// Tela exibida na partida do dispositivo.
// =====================================================================
void DisplayView::showBoot() {
  display.clearDisplay();
  drawHeader("AFINADOR");

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(4, 22);
  display.print("Nota + pauta");

  display.setCursor(4, 36);
  display.print("Clave de Sol");

  display.display(); // envia o framebuffer para o OLED.
}

// =====================================================================
// DisplayView::showError
// ---------------------------------------------------------------------
// Tela de erro genérica. Recebe uma mensagem curta para exibir no corpo.
// =====================================================================
void DisplayView::showError(const char *message) {
  display.clearDisplay();
  drawHeader("ERRO");

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 24);
  display.print(message);

  display.display();
}

// =====================================================================
// DisplayView::showListening
// ---------------------------------------------------------------------
// Tela usada enquanto não há nota estabilizada. Mostra:
//   - cabeçalho "OUVINDO";
//   - "--" no lugar da nota;
//   - pauta vazia (com clave de sol e "...");
//   - barra de nível baseada no RMS atual.
// =====================================================================
void DisplayView::showListening(float rms) {
  display.clearDisplay();
  drawHeader("OUVINDO");

  // "--" grande no canto esquerdo (placeholder da nota).
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(8, 21);
  display.print("--");

  // Converte RMS em "nível" da barra (0..kListeningMaxLevel).
  int level = (int)(rms / kListeningRmsPerLevel);
  if (level > kListeningMaxLevel) {
    level = kListeningMaxLevel;
  }

  // Pauta com clave, sem nota.
  NoteInfo emptyNote = {false, "--", 0, 0, 0.0f, 0};
  drawStaffNote(emptyNote);

  // Barra de nível na parte de baixo.
  display.drawRect(8, 55, 112, 8, SSD1306_WHITE);
  display.fillRect(10, 57, level, 4, SSD1306_WHITE);

  display.display();
}

// =====================================================================
// DisplayView::showNote
// ---------------------------------------------------------------------
// Tela principal do afinador quando temos uma nota válida.
// Se a leitura não for válida, delega para showListening().
// =====================================================================
void DisplayView::showNote(const TunerReading &reading) {
  // Sem leitura válida -> tela de "ouvindo".
  if (!reading.valid) {
    showListening(reading.pitch.rms);
    return;
  }

  display.clearDisplay();
  drawHeader("AFINADOR");

  display.setTextColor(SSD1306_WHITE);

  // ----- Nota grande (ex.: "A4") no canto superior esquerdo. -----
  display.setTextSize(2);
  display.setCursor(0, 18);
  display.print(reading.note.name);
  display.print(reading.note.octave);

  // ----- Desvio em cents em texto pequeno (ex.: "+12c"). -----
  display.setTextSize(1);
  display.setCursor(0, 38);
  if (reading.note.cents > 0) {
    display.print("+");
  }
  display.print(reading.note.cents);
  display.print("c");

  // ----- Status textual: GRAVE / AFINADO / AGUDO. -----
  display.setCursor(0, 48);
  display.print(statusText(reading.status));

  // ----- Pauta com a nota desenhada e barra de cents. -----
  drawStaffNote(reading.note);
  drawTuningBar(reading.note.cents);

  display.display();
}

// =====================================================================
// DisplayView::drawHeader
// ---------------------------------------------------------------------
// Limpa a faixa superior (16 px do topo, "amarela" em OLEDs bicolor)
// e escreve o título informado.
// =====================================================================
void DisplayView::drawHeader(const char *title) {
  display.fillRect(0, 0,
                   AppConfig::DisplayWidth,
                   AppConfig::DisplayYellowHeight,
                   SSD1306_BLACK);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 4);
  display.print(title);
}

// =====================================================================
// DisplayView::drawStaffNote
// ---------------------------------------------------------------------
// Desenha:
//   1) as 5 linhas horizontais da pauta;
//   2) uma clave de sol "compacta" estilizada (símbolos em pixel-art);
//   3) "ledger lines" acima/abaixo da pauta, se a nota cair fora dela;
//   4) um "#" pequeno se a nota for sustenida;
//   5) a "cabeça" da nota (círculo) e a haste vertical.
//
// Se note.valid == false, desenha apenas a pauta + clave + "...".
// =====================================================================
void DisplayView::drawStaffNote(const NoteInfo &note) {
  // 1) As 5 linhas da pauta.
  for (int i = 0; i < 5; i++) {
    int y = kStaffTopLineY + (i * kStaffLineGap);
    display.drawFastHLine(kStaffLeftX, y, kStaffRightX - kStaffLeftX, SSD1306_WHITE);
  }

  // 2) Clave de sol compacta para o display 128x64.
  display.drawCircle(68, 33, 5, SSD1306_WHITE);
  display.drawCircle(68, 33, 2, SSD1306_WHITE);
  display.drawFastVLine(68, 20, 30, SSD1306_WHITE);
  display.drawPixel(67, 49, SSD1306_WHITE);
  display.drawPixel(69, 49, SSD1306_WHITE);
  display.drawPixel(70, 48, SSD1306_WHITE);

  // Sem nota -> "..." indicando "esperando som".
  if (!note.valid) {
    display.setTextSize(1);
    display.setCursor(82, 31);
    display.print("...");
    return;
  }

  // 3) Calcula o Y da "bolinha" da nota na pauta.
  int noteY = staffYForNote(note);

  // 3a) Linhas suplementares (ledger lines) ABAIXO da pauta.
  if (noteY > kStaffBottomLineY + 3) {
    for (int y = kStaffBottomLineY + kStaffLineGap; y <= noteY + 3; y += kStaffLineGap) {
      display.drawFastHLine(kStaffNoteX - 9, y, 18, SSD1306_WHITE);
    }
  }
  // 3b) Linhas suplementares ACIMA da pauta.
  else if (noteY < kStaffTopLineY - 3) {
    for (int y = kStaffTopLineY - kStaffLineGap; y >= noteY - 3; y -= kStaffLineGap) {
      display.drawFastHLine(kStaffNoteX - 9, y, 18, SSD1306_WHITE);
    }
  }

  // 4) Sustenido (#) à esquerda da nota, se aplicável.
  if (strchr(note.name, '#') != nullptr) {
    display.setTextSize(1);
    display.setCursor(kStaffNoteX - 17, noteY - 4);
    display.print("#");
  }

  // 5) Cabeça da nota (círculo cheio) + dois pixels apagados nas pontas
  //    para dar uma leve aparência ovalada (estilo nota musical).
  display.fillCircle(kStaffNoteX, noteY, 4, SSD1306_WHITE);
  display.drawPixel(kStaffNoteX + 4, noteY - 2, SSD1306_BLACK);
  display.drawPixel(kStaffNoteX + 4, noteY + 2, SSD1306_BLACK);

  // Haste: aponta para cima para notas baixas, para baixo nas altas.
  if (noteY >= kStaffTopLineY + (2 * kStaffLineGap)) {
    display.drawFastVLine(kStaffNoteX + 5, noteY - 18, 19, SSD1306_WHITE);
  } else {
    display.drawFastVLine(kStaffNoteX - 5, noteY, 19, SSD1306_WHITE);
  }
}

// =====================================================================
// DisplayView::drawTuningBar
// ---------------------------------------------------------------------
// Barra horizontal no rodapé que mostra o desvio em cents.
//   - Saturada em [-50, +50] cents;
//   - Marcador central indica "0 cents" (perfeitamente afinado);
//   - Um retângulo pequeno desliza para a esquerda/direita.
// =====================================================================
void DisplayView::drawTuningBar(int cents) {
  // Saturação em ±50 cents (limite de tolerância visual).
  if (cents < -kBarMaxCents) {
    cents = -kBarMaxCents;
  }
  if (cents > kBarMaxCents) {
    cents = kBarMaxCents;
  }

  const int center = kBarX + (kBarWidth / 2);
  const int pos    = center + (int)((cents / (float)kBarMaxCents) * (kBarWidth / 2));

  // Contorno da barra.
  display.drawRect(kBarX, kBarY, kBarWidth, kBarHeight, SSD1306_WHITE);
  // Marcador central (linha vertical).
  display.drawFastVLine(center, kBarY - 2, kBarHeight + 4, SSD1306_WHITE);
  // Indicador móvel (5 px de largura, centrado em pos).
  display.fillRect(pos - 2, kBarY + 2, 5, kBarHeight - 4, SSD1306_WHITE);
}

// =====================================================================
// DisplayView::noteNameToIndex
// ---------------------------------------------------------------------
// Converte o nome da nota para um índice 0..6 dentro da escala diatônica
// (C=0, D=1, E=2, F=3, G=4, A=5, B=6). Notas sustenidas usam o índice
// da nota natural correspondente — para a posição na pauta isso basta,
// já que o "#" é desenhado separadamente como acidente.
// =====================================================================
int DisplayView::noteNameToIndex(const char *name) const {
  if (strcmp(name, "C") == 0 || strcmp(name, "C#") == 0) return 0;
  if (strcmp(name, "D") == 0 || strcmp(name, "D#") == 0) return 1;
  if (strcmp(name, "E") == 0)                            return 2;
  if (strcmp(name, "F") == 0 || strcmp(name, "F#") == 0) return 3;
  if (strcmp(name, "G") == 0 || strcmp(name, "G#") == 0) return 4;
  if (strcmp(name, "A") == 0 || strcmp(name, "A#") == 0) return 5;
  if (strcmp(name, "B") == 0)                            return 6;
  return -1; // nome desconhecido
}

// =====================================================================
// DisplayView::staffYForNote
// ---------------------------------------------------------------------
// Converte uma nota (nome + oitava) em uma coordenada Y dentro da
// pauta. A pauta usada é em CLAVE DE SOL: a linha de baixo é E4.
//
// Cada "passo diatônico" (ex.: E4 -> F4) ocupa metade do espaçamento
// entre linhas (kStaffLineGap / 2). Por isso usamos halfGap.
//
// O loop while(...) "redobra a oitava" para forçar a nota a caber
// dentro de uma faixa Y razoável da tela. É uma forma de evitar
// desenhar a nota muito longe da pauta quando a oitava vem inesperada.
// =====================================================================
int DisplayView::staffYForNote(const NoteInfo &note) const {
  const int halfGap   = kStaffLineGap / 2;
  const int noteIndex = noteNameToIndex(note.name);

  // Nome desconhecido -> joga na linha de baixo da pauta.
  if (noteIndex < 0) {
    return kStaffBottomLineY;
  }

  // Posição "ideal" do E4 (linha mais baixa da pauta) na nossa
  // numeração diatônica: oitava 4, índice 2 (E).
  const int e4Index = (4 * 7) + 2;

  // Calcula a posição Y inicial.
  int writtenOctave   = note.octave;
  int writtenIndex    = (writtenOctave * 7) + noteIndex;
  int stepsFromBottom = writtenIndex - e4Index;
  int y               = kStaffBottomLineY - (stepsFromBottom * halfGap);

  // Se ficou abaixo demais (perto do rodapé), sobe uma oitava virtual.
  while (y > kStaffYLowerLimit) {
    writtenOctave++;
    writtenIndex    = (writtenOctave * 7) + noteIndex;
    stepsFromBottom = writtenIndex - e4Index;
    y               = kStaffBottomLineY - (stepsFromBottom * halfGap);
  }

  // Se ficou acima demais (perto do topo), desce uma oitava virtual.
  while (y < kStaffYUpperLimit) {
    writtenOctave--;
    writtenIndex    = (writtenOctave * 7) + noteIndex;
    stepsFromBottom = writtenIndex - e4Index;
    y               = kStaffBottomLineY - (stepsFromBottom * halfGap);
  }

  return y;
}

// =====================================================================
// DisplayView::statusText
// ---------------------------------------------------------------------
// Traduz o enum TuningStatus para o texto exibido na tela.
// =====================================================================
const char *DisplayView::statusText(TuningStatus status) const {
  switch (status) {
    case TuningStatus::Flat:      return "GRAVE";
    case TuningStatus::InTune:    return "AFINADO";
    case TuningStatus::Sharp:     return "AGUDO";
    case TuningStatus::Listening:
    default:                      return "OUVINDO";
  }
}
