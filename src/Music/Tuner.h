#pragma once

#include <Arduino.h>

#include "NoteInfo.h"
#include "PitchDetector.h"

// =====================================================================
// TuningStatus
// ---------------------------------------------------------------------
// Em qual "estado" o afinador está em relação à nota alvo:
//   Listening -> ainda procurando uma nota estável.
//   Flat      -> nota detectada, mas grave demais (cents < -10).
//   InTune    -> nota dentro da janela de afinação (|cents| <= 10).
//   Sharp     -> nota detectada, mas aguda demais (cents > 10).
// =====================================================================
enum class TuningStatus {
  Listening,
  Flat,
  InTune,
  Sharp
};

// =====================================================================
// TunerProfile
// ---------------------------------------------------------------------
// Define em qual contexto interpretamos a frequência detectada:
//   Guitar  -> cordas-padrão da guitarra/violão.
//   Bass    -> cordas-padrão do contrabaixo.
//   Ukulele -> cordas-padrão do ukulele soprano (GCEA).
//   Viola   -> viola caipira (Cebolão em Mi: E/B/G#/E/B).
//   Auto    -> modo cromático (qualquer nota, sem favoritismo).
// =====================================================================
enum class TunerProfile {
  Guitar,
  Bass,
  Ukulele,
  Viola,
  Auto
};

// =====================================================================
// StringTarget
// ---------------------------------------------------------------------
// Representa uma corda solta (open string) de um instrumento — é o
// alvo que o afinador tenta casar com a frequência detectada.
// =====================================================================
struct StringTarget {
  const char *name;       // Nome da nota (ex.: "E", "A").
  int         octave;     // Oitava da corda solta.
  int         midi;       // Número MIDI da corda.
  float       frequency;  // Frequência ideal em Hz.
};

// =====================================================================
// TunerReading
// ---------------------------------------------------------------------
// Leitura completa entregue pelo Tuner ao consumidor (UI/log):
//   valid         -> true se a nota está estabilizada e pronta para exibir.
//   pitch         -> dados do PitchDetector (frequência *suavizada*,
//                    RMS, confiança, lags de diagnóstico).
//   rawFrequency  -> frequência crua devolvida pelo detector ANTES de
//                    qualquer suavização ou normalização de oitava.
//                    Usada apenas para diagnóstico/log.
//   note          -> nota musical mapeada a partir da frequência.
//   status        -> situação atual (Listening, Flat, InTune, Sharp).
//
// TODO: incluir aqui também `octaveRatio` (fator aplicado em
// normalizeForTargets) e `rejectedReason` (motivo do descarte quando
// valid=false). Exigem propagação por mais camadas; deixados para uma
// próxima iteração de instrumentação.
// =====================================================================
struct TunerReading {
  bool          valid;
  PitchResult   pitch;
  float         rawFrequency;
  NoteInfo      note;
  TuningStatus  status;
};

// =====================================================================
// Tuner
// ---------------------------------------------------------------------
// O "cérebro" do afinador. Recebe blocos de áudio crus, pede ao
// PitchDetector uma frequência e converte essa frequência em uma
// nota musical, aplicando:
//
//   - Tentativa em DOIS perfis (baixo grave e geral) para cobrir
//     toda a faixa do instrumento;
//   - Normalização de oitavas: se detectarmos um harmônico em vez da
//     fundamental, ainda casamos com a corda esperada;
//   - Estabilidade temporal: a nota só é "fixada" depois de aparecer
//     em frames consecutivos;
//   - Suavização exponencial: evita o display tremer entre leituras.
// =====================================================================
class Tuner {
public:
  Tuner();

  // Processa um bloco de áudio e retorna o estado atual do afinador.
  TunerReading update(const int32_t *samples, size_t sampleCount);

  // Retorna o último perfil que produziu uma leitura válida — usado
  // pelo log CSV para diagnóstico. Quando ainda não houve match algum,
  // devolve TunerProfile::Auto como valor neutro de "indefinido".
  TunerProfile lastProfile() const {
    return hasRememberedProfile ? rememberedProfile : TunerProfile::Auto;
  }

private:
  // Motor de detecção de frequência (autocorrelação).
  PitchDetector detector;

  // Última leitura "válida" — usada para "segurar" a nota por alguns
  // frames quando o sinal cai brevemente.
  TunerReading lastReading;

  // Frequência suavizada (filtro EMA) para o display não tremer.
  float smoothedFrequency;

  // Quantos frames ainda podemos "segurar" a última nota válida.
  uint8_t holdFramesLeft;

  // Nota MIDI candidata atual e há quantos frames seguidos ela aparece.
  int     candidateMidi;
  uint8_t candidateFrames;

  // -------- Memória do último perfil bem-sucedido --------------------
  // Otimização: se um perfil (Bass/Guitar/Auto) deu match recentemente,
  // tentamos ele PRIMEIRO no próximo frame. Isso evita rodar o detector
  // duas vezes por frame em regime estável (ex.: usuário afinando o
  // mesmo violão durante 30 segundos).
  //
  // Para evitar "lock-in" em um perfil errado, a memória expira após
  // kProfileMemoryTimeoutMs sem novos matches — aí voltamos a tentar
  // todos os perfis na ordem original (caminho de fallback).
  bool         hasRememberedProfile;       // true se há um perfil memorizado vigente.
  TunerProfile rememberedProfile;          // qual perfil foi o último bem-sucedido.
  uint32_t     lastProfileSuccessMs;       // timestamp do último match (millis()).

  // -------- Helpers internos (privados) ------------------------------
  // Classifica o desvio em cents como Flat / InTune / Sharp.
  TuningStatus statusForCents(int cents) const;

  // Toma um PitchResult já obtido e tenta confirmar uma nota estável.
  TunerReading processPitch(const PitchResult &pitch, TunerProfile profile);

  // Mapeia frequência -> nota, escolhendo a estratégia certa para o perfil.
  NoteInfo noteForProfile(float frequency, TunerProfile profile) const;

  // Versão para perfis de instrumento: compara com a lista de cordas.
  NoteInfo noteFromTargets(float frequency,
                           const StringTarget *targets,
                           size_t targetCount) const;

  // "Conserta" a oitava da frequência se ela for harmônico do alvo
  // (por exemplo: detectamos 220 Hz quando a corda Mi é 110 Hz).
  float normalizeForTargets(float frequency,
                            const StringTarget *targets,
                            size_t targetCount) const;

  // Versão cromática (sem instrumento específico).
  NoteInfo noteFromFrequency(float frequency) const;

  // Constrói uma TunerReading do tipo "ainda estou ouvindo".
  TunerReading listeningReading(const PitchResult &pitch);

  // Reseta a contagem de frames estáveis da nota candidata.
  void resetCandidate();
};
