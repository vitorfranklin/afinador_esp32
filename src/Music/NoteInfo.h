#pragma once

// =====================================================================
// NoteInfo
// ---------------------------------------------------------------------
// Estrutura simples que descreve uma nota musical detectada.
// Ela é preenchida pelo Tuner e consumida pela camada de UI (display).
//
// Campos:
//   valid            -> true quando a nota foi reconhecida com confiança.
//   name             -> nome da nota em notação inglesa: "C", "C#", "D"...
//                       (em português: Dó, Dó#, Ré, ...).
//   octave           -> número da oitava (ex.: 4 corresponde ao Lá 440Hz).
//   midi             -> número MIDI da nota (Lá 440Hz = 69).
//   targetFrequency  -> frequência teórica ideal da nota, em Hz.
//   cents            -> diferença em "cents" entre a frequência detectada
//                       e a frequência ideal. 1 semitom = 100 cents.
//                       Negativo = grave demais; positivo = agudo demais.
// =====================================================================
struct NoteInfo {
  bool valid;             // Indica se a nota é válida/confiável.
  const char *name;       // Nome textual da nota (ex.: "A", "C#").
  int octave;             // Número da oitava da nota.
  int midi;               // Número MIDI correspondente.
  float targetFrequency;  // Frequência ideal (em Hertz) da nota.
  int cents;              // Desvio em cents em relação ao ideal.
};
