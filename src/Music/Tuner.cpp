#include "Tuner.h"

#include "AppConfig.h"
#include <math.h>

// =====================================================================
// Constantes "anônimas" (private to file): perfis e tabelas de cordas.
// ---------------------------------------------------------------------
// Mantemos esses valores como constantes locais ao .cpp para que não
// "vazem" ao resto do projeto — são detalhes de implementação do Tuner.
// =====================================================================

// Perfil de detecção PADRÃO: faixa larga (70–1200 Hz) cobrindo a maioria
// das notas de violão/guitarra e voz.
static const PitchDetectProfile kNormalPitchProfile = {
  /*minFrequency  */ 70.0f,
  /*maxFrequency  */ 1200.0f,
  /*minRms        */ 45000.0f,
  /*minPeak       */ 120000.0f,
  /*minConfidence */ 0.56f
};

// Perfil de detecção GRAVE: faixa baixa (35–500 Hz) para o baixo, onde
// o período é muito longo e o detector precisa de uma janela específica.
static const PitchDetectProfile kBassPitchProfile = {
  /*minFrequency  */ 35.0f,
  /*maxFrequency  */ 500.0f,
  /*minRms        */ 45000.0f,
  /*minPeak       */ 120000.0f,
  /*minConfidence */ 0.56f
};

// As 6 cordas-padrão do violão/guitarra (E2, A2, D3, G3, B3, E4).
static const StringTarget kGuitarTargets[] = {
  {"E", 2, 40,  82.41f},
  {"A", 2, 45, 110.00f},
  {"D", 3, 50, 146.83f},
  {"G", 3, 55, 196.00f},
  {"B", 3, 59, 246.94f},
  {"E", 4, 64, 329.63f}
};

// As 4 cordas-padrão do contrabaixo (E1, A1, D2, G2).
static const StringTarget kBassTargets[] = {
  {"E", 1, 28, 41.20f},
  {"A", 1, 33, 55.00f},
  {"D", 2, 38, 73.42f},
  {"G", 2, 43, 98.00f}
};

// As 4 cordas-padrão do ukulele soprano (afinação GCEA "reentrant" —
// nota: o G é AGUDO, não grave; é o que dá o som característico do
// ukulele). Frequências em Hz com base em A4=440.
static const StringTarget kUkuleleTargets[] = {
  {"C", 4, 60, 261.63f},
  {"E", 4, 64, 329.63f},
  {"G", 4, 67, 392.00f},
  {"A", 4, 69, 440.00f}
};

// As 5 ordens (pares duplos) da viola caipira na afinação CEBOLÃO EM MI
// (E-B-G#-E-B), uma das mais comuns no sertão brasileiro. Listadas
// como cordas individuais (cada par soa em uníssono ou em oitava
// dependendo do par; do ponto de vista do detector é a mesma altura).
//
// Frequências (A4=440 Hz):
//   1ª ordem: E4  = 329.63 Hz
//   2ª ordem: B3  = 246.94 Hz
//   3ª ordem: G#3 = 207.65 Hz   <- foco do diagnóstico do usuário
//   4ª ordem: E3  = 164.81 Hz
//   5ª ordem: B2  = 123.47 Hz
//
// O nome "G#" segue a convenção da tabela do detector (sustenido).
static const StringTarget kViolaTargets[] = {
  {"B",  2, 47, 123.47f},
  {"E",  3, 52, 164.81f},
  {"G#", 3, 56, 207.65f},
  {"B",  3, 59, 246.94f},
  {"E",  4, 64, 329.63f}
};

// "Açúcar sintático" para descobrir o tamanho de um array em compile-time.
template <typename T, size_t N>
static constexpr size_t arrayLen(const T (&)[N]) { return N; }

// Frequência de fronteira entre "modo grave" e "modo geral".
// Abaixo dela tratamos como baixo; igual ou acima, como guitarra/cromático.
static constexpr float kBassBoundaryHz = 70.0f;

// Quantas amostras da janela usamos para o perfil "normal" (mais curto
// porque frequências altas têm períodos curtos — não precisamos de
// muita janela para boa correlação).
static constexpr size_t kNormalWindowSamples = 1024;

// Quanto tempo a memória do último perfil bem-sucedido permanece
// válida. Após esse tempo sem novos matches, o Tuner volta a tentar
// todos os perfis na ordem original (modo "exploração").
//
// Por que 3000 ms?
//   - Curto o bastante para reagir a uma troca de instrumento real
//     (usuário pega o baixo depois de afinar o violão).
//   - Longo o bastante para sobreviver a pausas curtas entre notas
//     sem "esquecer" o instrumento atual.
static constexpr uint32_t kProfileMemoryTimeoutMs = 3000;

// =====================================================================
// Construtor
// ---------------------------------------------------------------------
// Inicializa todos os campos para um estado "limpo": sem nota, sem
// frequência suavizada, sem candidato em estabilização e sem memória
// de perfil.
// =====================================================================
Tuner::Tuner()
  : lastReading{
        false,                                     // valid
        {false, 0.0f, 0.0f, 0.0f, 0, 0},           // pitch (selectedLag/candidateLag = 0)
        0.0f,                                      // rawFrequency
        {false, "--", 0, 0, 0.0f, 0},              // note
        TuningStatus::Listening                    // status
    },
    smoothedFrequency(0.0f),
    holdFramesLeft(0),
    candidateMidi(-1),
    candidateFrames(0),
    hasRememberedProfile(false),
    rememberedProfile(TunerProfile::Auto),
    lastProfileSuccessMs(0) {
}

// =====================================================================
// Tuner::update
// ---------------------------------------------------------------------
// Ponto de entrada chamado a cada bloco de áudio. A estratégia é:
//
//   0) Caminho rápido (memória de perfil): se nas últimas leituras
//      um perfil específico vinha dando match, tenta SÓ ele primeiro.
//      Isso evita rodar o detector duas vezes por frame em regime
//      estável, economizando CPU.
//   1) Caminho amplo (fallback): se o caminho rápido não confirmou
//      nada, executa a estratégia original — perfil GRAVE no bloco
//      inteiro + perfil NORMAL em janela curta + tentativas ordenadas
//      por faixa de frequência.
//   2) Se nada for confirmado em nenhum caminho, devolve "Listening"
//      (ou segura a última nota válida por alguns frames, dependendo
//      do nível de sinal).
//
// A cada match bem-sucedido, memorizamos o perfil e o timestamp.
// A memória expira após kProfileMemoryTimeoutMs ms — isso evita
// "lock-in" em um perfil errado quando o usuário troca de instrumento.
// =====================================================================
TunerReading Tuner::update(const int32_t *samples, size_t sampleCount) {
  uint32_t now = millis();

  // 1) Recorte da janela "normal": pega as ÚLTIMAS kNormalWindowSamples
  //    amostras (parte mais recente do bloco).
  size_t normalCount = sampleCount;
  if (normalCount > kNormalWindowSamples) {
    normalCount = kNormalWindowSamples;
  }
  const int32_t *normalSamples = samples + (sampleCount - normalCount);

  // -------------------------------------------------------------------
  // 0) CAMINHO RÁPIDO — só se há um perfil memorizado AINDA válido.
  //    Pulamos o segundo detect() quando dá match, economizando CPU.
  // -------------------------------------------------------------------
  bool memoryStillFresh = hasRememberedProfile &&
                          (now - lastProfileSuccessMs) < kProfileMemoryTimeoutMs;

  if (memoryStillFresh) {
    if (rememberedProfile == TunerProfile::Bass) {
      // Perfil grave precisa do bloco inteiro (períodos longos).
      PitchResult p = detector.detect(samples, sampleCount, kBassPitchProfile);
      if (p.hasPitch) {
        TunerReading r = processPitch(p, TunerProfile::Bass);
        if (r.valid) {
          // Renova o timestamp da memória — perfil continua quente.
          lastProfileSuccessMs = now;
          return r;
        }
      }
    } else {
      // Guitar, Ukulele, Viola e Auto compartilham a mesma janela curta
      // (todos operam predominantemente em frequências >= kBassBoundaryHz).
      // Viola tem cordas B2 e E3 abaixo disso, mas se foi memorizada nesse
      // perfil é provável que o usuário toque agora cordas mais altas;
      // se a tentativa rápida falhar, o caminho amplo abaixo vai cobrir
      // o caso grave também.
      PitchResult p = detector.detect(normalSamples, normalCount, kNormalPitchProfile);
      if (p.hasPitch) {
        TunerReading r = processPitch(p, rememberedProfile);
        if (r.valid) {
          lastProfileSuccessMs = now;
          return r;
        }
      }
    }
    // Caiu aqui: o perfil memorizado falhou neste frame. NÃO esquecemos
    // a memória ainda — só apagamos quando o timeout expirar — mas
    // seguimos para o caminho amplo abaixo.
  }

  // Se chegou aqui, o caminho rápido não resolveu (ou não estava
  // disponível). Se a memória já expirou, limpamos para evitar
  // confusão em logs / debug.
  if (hasRememberedProfile && (now - lastProfileSuccessMs) >= kProfileMemoryTimeoutMs) {
    hasRememberedProfile = false;
  }

  // -------------------------------------------------------------------
  // 1) CAMINHO AMPLO (semântica idêntica à versão anterior).
  // -------------------------------------------------------------------

  // 1a) Tenta detectar pitch no perfil GRAVE (bloco inteiro).
  PitchResult bassPitch = detector.detect(samples, sampleCount, kBassPitchProfile);

  // 1b) Se a frequência detectada está claramente na faixa do baixo,
  //     processamos como baixo de imediato.
  if (bassPitch.hasPitch && bassPitch.frequency < kBassBoundaryHz) {
    TunerReading bassReading = processPitch(bassPitch, TunerProfile::Bass);
    if (bassReading.valid) {
      // Memoriza o perfil para o próximo frame.
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Bass;
      lastProfileSuccessMs = now;
      return bassReading;
    }
  }

  // 1c) Tenta também o perfil NORMAL (janela menor, faixa mais alta).
  PitchResult normalPitch = detector.detect(normalSamples, normalCount, kNormalPitchProfile);

  if (normalPitch.hasPitch && normalPitch.frequency >= kBassBoundaryHz) {
    // 1c-i) Primeiro como guitarra (ajusta oitavas e casa com cordas).
    //       Mantemos como prioridade nº 1 para não regredir comportamento
    //       histórico do violão — onde a sobreposição com ukulele é
    //       mínima (apenas E4 é compartilhado entre as duas tabelas).
    TunerReading guitarReading = processPitch(normalPitch, TunerProfile::Guitar);
    if (guitarReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Guitar;
      lastProfileSuccessMs = now;
      return guitarReading;
    }

    // 1c-ii) Se não casou violão, tenta UKULELE antes do modo cromático.
    //        Cordas C4/G4/A4 não existem como cordas de violão, então
    //        antes caíam direto no Auto e mal validavam (porque o Auto
    //        tem tolerância mais rígida e o ukulele tem detecções
    //        frequentemente intercaladas com lixo).
    TunerReading ukuleleReading = processPitch(normalPitch, TunerProfile::Ukulele);
    if (ukuleleReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Ukulele;
      lastProfileSuccessMs = now;
      return ukuleleReading;
    }

    // 1c-iii) Tenta VIOLA CAIPIRA (Cebolão em E). Cobre G#3 e E3 que
    //         não existem nem no violão nem no ukulele. E4 e B3 já
    //         tendem a ter casado em Guitar, mas viola serve de rede
    //         de segurança caso o desvio em cents fosse grande nesses
    //         perfis.
    TunerReading violaReading = processPitch(normalPitch, TunerProfile::Viola);
    if (violaReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Viola;
      lastProfileSuccessMs = now;
      return violaReading;
    }

    // 1c-iv) Se não casou nenhuma corda específica, cai para o cromático.
    TunerReading chromaticReading = processPitch(normalPitch, TunerProfile::Auto);
    if (chromaticReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Auto;
      lastProfileSuccessMs = now;
      return chromaticReading;
    }
  }

  // 1d) Última tentativa com a leitura grave. Aproveitamos para também
  //     testar VIOLA CAIPIRA aqui — as cordas B2 (123 Hz) e E3 (165 Hz)
  //     da viola caem na faixa do detector grave, e nunca seriam pegas
  //     pelo caminho normal acima (frequência abaixo de kBassBoundaryHz).
  if (bassPitch.hasPitch) {
    // Tenta Viola PRIMEIRO no caminho grave: se não for baixo de fato,
    // pode ser viola/G# baixo.
    TunerReading violaGraveReading = processPitch(bassPitch, TunerProfile::Viola);
    if (violaGraveReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Viola;
      lastProfileSuccessMs = now;
      return violaGraveReading;
    }

    TunerReading bassReading = processPitch(bassPitch, TunerProfile::Bass);
    if (bassReading.valid) {
      hasRememberedProfile = true;
      rememberedProfile    = TunerProfile::Bass;
      lastProfileSuccessMs = now;
      return bassReading;
    }
  }

  // -------------------------------------------------------------------
  // 2) Nada estabilizou. Decide entre "estou ouvindo" e "segurar a última".
  // -------------------------------------------------------------------
  PitchResult lastPitch = normalPitch.hasPitch ? normalPitch : bassPitch;

  // 2a) Se o sinal está praticamente em silêncio: zera tudo e mostra "ouvindo".
  if (lastPitch.rms < AppConfig::NoiseFloorRms) {
    smoothedFrequency = 0.0f;
    holdFramesLeft    = 0;
    resetCandidate();
    return listeningReading(lastPitch);
  }

  // 2b) Há sinal, mas instável. Se ainda temos "hold" sobrando, mantém
  //     a última nota válida visível (evita pisca-pisca no display).
  if (holdFramesLeft > 0 && lastReading.valid) {
    holdFramesLeft--;
    return lastReading;
  }

  // 2c) Acabou o hold: limpa estado e volta a "ouvindo".
  smoothedFrequency = 0.0f;
  resetCandidate();
  return listeningReading(lastPitch);
}

// =====================================================================
// Tuner::processPitch
// ---------------------------------------------------------------------
// Recebe um PitchResult do detector e tenta produzir uma TunerReading
// VÁLIDA. As regras são:
//   - normalizar oitava se for perfil de instrumento;
//   - aceitar somente se a nota está dentro da faixa e dos cents;
//   - exigir TunerStableFrames frames consecutivos antes de confirmar;
//   - aplicar suavização exponencial à frequência exibida.
// =====================================================================
TunerReading Tuner::processPitch(const PitchResult &pitch, TunerProfile profile) {
  // 1) Normaliza a frequência considerando harmônicos/oitavas (instrumentos).
  float tunerFrequency = pitch.frequency;
  if (profile == TunerProfile::Guitar) {
    tunerFrequency = normalizeForTargets(pitch.frequency, kGuitarTargets, arrayLen(kGuitarTargets));
  } else if (profile == TunerProfile::Bass) {
    tunerFrequency = normalizeForTargets(pitch.frequency, kBassTargets, arrayLen(kBassTargets));
  } else if (profile == TunerProfile::Ukulele) {
    tunerFrequency = normalizeForTargets(pitch.frequency, kUkuleleTargets, arrayLen(kUkuleleTargets));
  } else if (profile == TunerProfile::Viola) {
    tunerFrequency = normalizeForTargets(pitch.frequency, kViolaTargets, arrayLen(kViolaTargets));
  }

  // 2) Mapeia para uma nota candidata.
  NoteInfo candidateNote = noteForProfile(tunerFrequency, profile);

  // 3) Sanity-check: só prossegue se TODAS as condições passarem.
  bool usablePitch = pitch.hasPitch &&
                     pitch.rms >= AppConfig::NoiseFloorRms &&
                     tunerFrequency >= AppConfig::TunerMinFreq &&
                     tunerFrequency <= AppConfig::TunerMaxFreq &&
                     candidateNote.valid &&
                     abs(candidateNote.cents) <= AppConfig::TunerMaxNoteCents;

  if (!usablePitch) {
    // Não passou na triagem: devolve um "ainda ouvindo".
    return listeningReading(pitch);
  }

  // 4) Verifica estabilidade: a mesma nota MIDI precisa aparecer em
  //    "stableFramesNeeded" frames consecutivos antes de ser "fixada".
  //
  // Tolerância específica para ukulele e viola caipira:
  //   Cordas de náilon (ukulele) e cordas dedilhadas com decaimento
  //   percussivo (viola) decaem MUITO rápido — várias detecções
  //   corretas nunca virariam "valid=1" porque a sequência era quebrada
  //   por frames silenciosos antes de bater 2 frames consecutivos.
  //   Para esses perfis aceitamos 1 frame estável, o que casa com o
  //   perfil sonoro deles. Violão/baixo continuam exigindo o valor
  //   original (TunerStableFrames=2), preservando o comportamento
  //   histórico nesses perfis.
  uint8_t stableFramesNeeded =
      (profile == TunerProfile::Ukulele || profile == TunerProfile::Viola)
          ? 1 : AppConfig::TunerStableFrames;

  int midi = candidateNote.midi;
  if (midi != candidateMidi) {
    // Mudou de nota: começa contagem do zero e reseta a frequência suave.
    candidateMidi     = midi;
    candidateFrames   = 1;
    smoothedFrequency = tunerFrequency;
  } else if (candidateFrames < stableFramesNeeded) {
    // Mesma nota: incrementa contagem.
    candidateFrames++;
  }

  // Ainda não atingiu o número de frames exigido -> segue ouvindo.
  if (candidateFrames < stableFramesNeeded) {
    return listeningReading(pitch);
  }

  // 5) Filtro exponencial (EMA): suaviza a frequência exibida.
  //    Quanto maior TunerSmoothing, mais "rápido" o display segue a nota.
  smoothedFrequency += AppConfig::TunerSmoothing * (tunerFrequency - smoothedFrequency);

  // Cria uma cópia do pitch já com a frequência suavizada.
  PitchResult smoothedPitch = pitch;
  smoothedPitch.frequency   = smoothedFrequency;

  // 6) Recalcula a nota com a frequência suavizada (cents mais estáveis).
  NoteInfo note = noteForProfile(smoothedFrequency, profile);
  if (!note.valid || abs(note.cents) > AppConfig::TunerMaxNoteCents) {
    return listeningReading(smoothedPitch);
  }

  // 7) Atualiza a "última leitura válida" e ativa o "hold" para
  //    segurar essa nota por alguns frames se o sinal sumir brevemente.
  //    rawFrequency = frequência crua original do detector, antes de
  //    qualquer normalização de oitava ou suavização EMA — útil para
  //    diagnosticar octave error nos logs.
  lastReading.valid        = true;
  lastReading.pitch        = smoothedPitch;
  lastReading.rawFrequency = pitch.frequency;
  lastReading.note         = note;
  lastReading.status       = statusForCents(note.cents);
  holdFramesLeft           = AppConfig::TunerHoldFrames;
  return lastReading;
}

// =====================================================================
// Tuner::noteForProfile
// ---------------------------------------------------------------------
// Decide qual mapeamento frequência -> nota usar dependendo do perfil.
// =====================================================================
NoteInfo Tuner::noteForProfile(float frequency, TunerProfile profile) const {
  if (profile == TunerProfile::Guitar) {
    return noteFromTargets(frequency, kGuitarTargets, arrayLen(kGuitarTargets));
  }
  if (profile == TunerProfile::Bass) {
    return noteFromTargets(frequency, kBassTargets, arrayLen(kBassTargets));
  }
  if (profile == TunerProfile::Ukulele) {
    return noteFromTargets(frequency, kUkuleleTargets, arrayLen(kUkuleleTargets));
  }
  if (profile == TunerProfile::Viola) {
    return noteFromTargets(frequency, kViolaTargets, arrayLen(kViolaTargets));
  }
  // TunerProfile::Auto -> qualquer nota cromática.
  return noteFromFrequency(frequency);
}

// =====================================================================
// Tuner::normalizeForTargets
// ---------------------------------------------------------------------
// Quando o detector pega um harmônico (múltiplo da fundamental), a
// frequência fica em 2x, 3x, 4x da nota real. Aqui tentamos algumas
// divisões padrão (1/2, 2/3, 1/3, 1/4) e ficamos com a candidata que
// melhor se encaixa em uma das cordas do instrumento.
// =====================================================================
float Tuner::normalizeForTargets(float frequency,
                                 const StringTarget *targets,
                                 size_t targetCount) const {
  if (frequency <= 0.0f) {
    return frequency;
  }

  // Se a frequência crua já casa com alguma corda, não mexe.
  NoteInfo directNote = noteFromTargets(frequency, targets, targetCount);
  if (directNote.valid) {
    return frequency;
  }

  // Lista de candidatas: a original + algumas razões de "subir oitava".
  const float candidates[] = {
    frequency,            // 1/1   -> original
    frequency * 0.5f,     // 1/2   -> uma oitava abaixo
    frequency * (2.0f/3.0f), // 2/3 -> compensa 3º harmônico
    frequency / 3.0f,     // 1/3   -> 3º harmônico puro
    frequency * 0.25f     // 1/4   -> duas oitavas abaixo
  };

  // Procura a candidata cujo "cents" fica mais próximo de zero.
  float best         = frequency;
  int   bestAbsCents = 9999;

  for (float f : candidates) {
    // Ignora candidatas fora da faixa do afinador.
    if (f < AppConfig::TunerMinFreq || f > AppConfig::TunerMaxFreq) {
      continue;
    }

    NoteInfo note = noteFromTargets(f, targets, targetCount);
    if (!note.valid) {
      continue;
    }

    int absCents = abs(note.cents);
    if (absCents < bestAbsCents) {
      best         = f;
      bestAbsCents = absCents;
    }
  }

  return best;
}

// =====================================================================
// Tuner::noteFromTargets
// ---------------------------------------------------------------------
// Dada uma frequência, encontra a corda do instrumento mais próxima
// (em cents) e devolve a NoteInfo correspondente. Se a corda mais
// próxima ainda estiver fora da janela TunerMaxNoteCents, a leitura
// é descartada (valid = false).
// ---------------------------------------------------------------------
// Lembrete da matemática:
//   cents = 1200 * log2(f / freq_alvo)
//   ex.: 1 oitava = 1200 cents, 1 semitom = 100 cents.
// =====================================================================
NoteInfo Tuner::noteFromTargets(float frequency,
                                const StringTarget *targets,
                                size_t targetCount) const {
  // Frequência inválida -> nota inválida.
  if (frequency <= 0.0f) {
    return {false, "--", 0, 0, 0.0f, 0};
  }

  const StringTarget *bestTarget   = nullptr;
  int                 bestAbsCents = 9999; // sentinela bem grande.
  int                 bestCents    = 0;

  // Percorre todas as cordas e fica com a mais próxima em cents.
  for (size_t i = 0; i < targetCount; i++) {
    int cents    = (int)roundf(1200.0f * log2f(frequency / targets[i].frequency));
    int absCents = abs(cents);
    if (absCents < bestAbsCents) {
      bestTarget   = &targets[i];
      bestAbsCents = absCents;
      bestCents    = cents;
    }
  }

  // Se nenhuma corda ficou perto o bastante, descarta.
  if (bestTarget == nullptr || bestAbsCents > AppConfig::TunerMaxNoteCents) {
    return {false, "--", 0, 0, 0.0f, 0};
  }

  return {
    true,
    bestTarget->name,
    bestTarget->octave,
    bestTarget->midi,
    bestTarget->frequency,
    bestCents
  };
}

// =====================================================================
// Tuner::noteFromFrequency
// ---------------------------------------------------------------------
// Conversão CROMÁTICA: frequência -> nota mais próxima na escala
// temperada (qualquer nota, não restrito a cordas do instrumento).
//
// Fórmulas de referência (afinação A4 = 440 Hz, MIDI 69):
//     midi   = 69 + 12 * log2(f / 440)
//     target = 440 * 2^((midi - 69) / 12)
//     cents  = 1200 * log2(f / target)
// =====================================================================
NoteInfo Tuner::noteFromFrequency(float frequency) const {
  // Tabela de nomes — índice 0 é Dó (C), 9 é Lá (A).
  static const char *noteNames[] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
  };

  if (frequency <= 0.0f) {
    return {false, "--", 0, 0, 0.0f, 0};
  }

  // Calcula a nota MIDI mais próxima.
  int midi = (int)roundf(69.0f + 12.0f * log2f(frequency / 440.0f));

  // Índice da nota dentro da oitava (0..11). O "+12) % 12" cuida de
  // valores negativos caso a frequência seja muito baixa.
  int noteIndex = ((midi % 12) + 12) % 12;

  // Convenção MIDI: oitava = (midi / 12) - 1.
  int octave = (midi / 12) - 1;

  // Frequência teórica perfeita dessa nota.
  float target = 440.0f * powf(2.0f, (midi - 69) / 12.0f);

  // Desvio da frequência real em relação à frequência teórica, em cents.
  int cents = (int)roundf(1200.0f * log2f(frequency / target));

  return {
    true,
    noteNames[noteIndex],
    octave,
    midi,
    target,
    cents
  };
}

// =====================================================================
// Tuner::listeningReading
// ---------------------------------------------------------------------
// Constrói uma TunerReading que diz "ainda não estabilizei nada".
// Atualiza lastReading para refletir esse estado, mantendo o último
// pitch (útil para mostrar o nível de RMS na tela de "ouvindo").
// =====================================================================
TunerReading Tuner::listeningReading(const PitchResult &pitch) {
  lastReading.valid        = false;
  lastReading.pitch        = pitch;
  lastReading.rawFrequency = pitch.frequency; // sem suavização aplicada.
  lastReading.note         = {false, "--", 0, 0, 0.0f, 0};
  lastReading.status       = TuningStatus::Listening;
  return lastReading;
}

// =====================================================================
// Tuner::resetCandidate
// ---------------------------------------------------------------------
// Esquece a nota candidata atual. Chamado quando perdemos o sinal ou
// quando trocamos de nota detectada.
// =====================================================================
void Tuner::resetCandidate() {
  candidateMidi   = -1;
  candidateFrames = 0;
}

// =====================================================================
// Tuner::statusForCents
// ---------------------------------------------------------------------
// Janela de tolerância de +/- 10 cents = "afinado". Fora disso o
// usuário precisa subir (Sharp) ou descer (Flat) a corda.
// =====================================================================
TuningStatus Tuner::statusForCents(int cents) const {
  if (cents < -10) {
    return TuningStatus::Flat;
  }
  if (cents > 10) {
    return TuningStatus::Sharp;
  }
  return TuningStatus::InTune;
}
