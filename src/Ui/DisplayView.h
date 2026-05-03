#pragma once

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "Music/NoteInfo.h"
#include "Music/Tuner.h"

// =====================================================================
// DisplayView
// ---------------------------------------------------------------------
// Cuida de TUDO que aparece no display OLED 128x64:
//   - tela inicial (showBoot);
//   - mensagem de erro (showError);
//   - tela de "ouvindo" (showListening);
//   - tela do afinador com a nota e a pauta (showNote).
//
// O resto do projeto NÃO precisa saber nada sobre Adafruit_GFX/SSD1306;
// basta chamar esses métodos públicos.
// =====================================================================
class DisplayView {
public:
  DisplayView();

  // Inicializa o I2C e o display. Retorna false se o OLED não responder.
  bool begin();

  // Telas pré-prontas exibidas em momentos específicos da execução:
  void showBoot();                          // tela inicial.
  void showError(const char *message);      // mensagem de erro.
  void showListening(float rms);            // "ouvindo..." + barra de nível.
  void showNote(const TunerReading &reading); // nota + pauta + barra de cents.

private:
  Adafruit_SSD1306 display; // driver gráfico do OLED SSD1306.

  // Helpers internos para montar a UI:
  void drawHeader(const char *title);            // faixa de título no topo.
  void drawStaffNote(const NoteInfo &note);      // pauta + clave + cabeça da nota.
  void drawTuningBar(int cents);                 // barra de cents (-50..+50).

  int  noteNameToIndex(const char *name) const;  // "C"->0, "D"->1 ... "B"->6.
  int  staffYForNote(const NoteInfo &note) const;// posição vertical da nota na pauta.
  const char *statusText(TuningStatus status) const; // status -> texto PT-BR.
};
