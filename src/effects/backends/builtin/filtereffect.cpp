#include "effects/backends/builtin/filtereffect.h"

#include "effects/backends/effectmanifest.h"
#include "engine/effects/engineeffectparameter.h"
#include "util/math.h"
#include "util/sample.h"

namespace {
constexpr double kMinCorner = 13;    // Hz
constexpr double kMaxCorner = 22050; // Hz

/// Limit Q to ~4 in case of overlap
/// Determined empirically at 1000 Hz
double limitQ(double hpf, double lpf, double q) {
    double ratio = hpf / lpf;
    if (ratio < 1.414 && ratio >= 1) {
        ratio -= 1;
        return math_min(q, 2 + ratio * ratio * ratio * 29);
    } else if (ratio < 1 && ratio >= 0.7) {
        return math_min(q, 2.0);
    } else if (ratio < 0.7 && ratio > 0.1) {
        ratio -= 0.1;
        return math_min(q, 4 - 2 / 0.6 * ratio);
    }
    return q;
}

/// Over one buffer, from dry when the filter starts and to dry when it stops
void crossfade(CSAMPLE* pFiltered,
        const CSAMPLE* pDry,
        SINT numSamples,
        bool wasActive,
        bool isActive) {
    if (!isActive) {
        SampleUtil::linearCrossfadeBuffersOut(
                pFiltered, pDry, numSamples, mixxx::kEngineChannelOutputCount);
    } else if (!wasActive) {
        SampleUtil::linearCrossfadeBuffersIn(
                pFiltered, pDry, numSamples, mixxx::kEngineChannelOutputCount);
    }
}
} // anonymous namespace

// static
QString FilterEffect::getId() {
    return "org.mixxx.effects.filter";
}

// static
EffectManifestPointer FilterEffect::getManifest() {
    EffectManifestPointer pManifest(new EffectManifest());
    pManifest->setId(getId());
    pManifest->setName(QObject::tr("Filter"));
    pManifest->setShortName(QObject::tr("Filter"));
    pManifest->setAuthor("The Mixxx Team");
    pManifest->setVersion("1.0");
    pManifest->setDescription(QObject::tr(
            "Allows only high or low frequencies to play."));
    pManifest->setEffectRampsFromDry(true);
    pManifest->setMetaknobDefault(0.5);

    EffectManifestParameterPointer lpf = pManifest->addParameter();
    lpf->setId("lpf");
    lpf->setName(QObject::tr("Low Pass Filter Cutoff"));
    lpf->setShortName(QObject::tr("LPF"));
    lpf->setDescription(QObject::tr(
            "Corner frequency ratio of the low pass filter"));
    lpf->setValueScaler(EffectManifestParameter::ValueScaler::Logarithmic);
    lpf->setUnitsHint(EffectManifestParameter::UnitsHint::Hertz);
    lpf->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedLeft);
    lpf->setNeutralPointOnScale(1);
    lpf->setRange(kMinCorner, kMaxCorner, kMaxCorner);

    EffectManifestParameterPointer q = pManifest->addParameter();
    q->setId("q");
    q->setName(QObject::tr("Resonance"));
    q->setShortName(QObject::tr("Q"));
    q->setDescription(QObject::tr(
            "Resonance of the filters\n"
            "Default: flat top")); // What does this mean?
    q->setValueScaler(EffectManifestParameter::ValueScaler::Logarithmic);
    q->setUnitsHint(EffectManifestParameter::UnitsHint::SampleRate);
    q->setRange(0.4, 0.707106781, 4.0); // 0.707106781 = Butterworth

    EffectManifestParameterPointer hpf = pManifest->addParameter();
    hpf->setId("hpf");
    hpf->setName(QObject::tr("High Pass Filter Cutoff"));
    hpf->setShortName(QObject::tr("HPF"));
    hpf->setDescription(QObject::tr(
            "Corner frequency ratio of the high pass filter"));
    hpf->setValueScaler(EffectManifestParameter::ValueScaler::Logarithmic);
    hpf->setUnitsHint(EffectManifestParameter::UnitsHint::Hertz);
    hpf->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedRight);
    hpf->setNeutralPointOnScale(0.0);
    hpf->setRange(kMinCorner, kMinCorner, kMaxCorner);

    return pManifest;
}

FilterGroupState::FilterGroupState(const mixxx::EngineParameters& engineParameters)
        : m_buffer(engineParameters.samplesPerBuffer()),
          m_lowActive(false),
          m_highActive(false) {
}

void FilterEffect::loadEngineEffectParameters(
        const QMap<QString, EngineEffectParameterPointer>& parameters) {
    m_pLPF = parameters.value("lpf");
    m_pQ = parameters.value("q");
    m_pHPF = parameters.value("hpf");
}

void FilterEffect::processChannel(
        FilterGroupState* pState,
        const CSAMPLE* pInput,
        CSAMPLE* pOutput,
        const mixxx::EngineParameters& engineParameters,
        const EffectEnableState enableState,
        const GroupFeatureState&) {
    const SINT numSamples = engineParameters.samplesPerBuffer();
    const auto sampleRate = engineParameters.sampleRate();
    const double hpf = m_pHPF->value();
    const double lpf = m_pLPF->value();
    const double q = limitQ(hpf, lpf, m_pQ->value());

    // At its neutral end a filter is bypassed. When disabling, both fade to dry,
    // this will fade from dry when enabling as well.
    const bool disabling = enableState == EffectEnableState::Disabling;
    const bool highActive = !disabling && hpf > kMinCorner;
    const bool lowActive = !disabling && lpf < kMaxCorner;
    const bool processHigh = highActive || pState->m_highActive;
    const bool processLow = lowActive || pState->m_lowActive;

    const CSAMPLE* pLowInput = pInput;
    if (processHigh) {
        CSAMPLE* pHighOutput = processLow ? pState->m_buffer.data() : pOutput;
        if (!pState->m_highActive) {
            // Glide in from the neutral end
            pState->m_highFilter.reset(sampleRate, kMinCorner, q);
        }
        if (highActive) {
            // A filter that fades out stays where it is.
            pState->m_highFilter.setTarget(sampleRate, hpf, q);
        }
        pState->m_highFilter.processHigh(pInput, pHighOutput, numSamples);
        crossfade(pHighOutput, pInput, numSamples, pState->m_highActive, highActive);
        pLowInput = pHighOutput;
    }

    if (processLow) {
        if (!pState->m_lowActive) {
            pState->m_lowFilter.reset(sampleRate, kMaxCorner, q);
            pState->m_lowFilter.settleAt(pLowInput[0], pLowInput[1]);
        }
        if (lowActive) {
            pState->m_lowFilter.setTarget(sampleRate, lpf, q);
        }
        pState->m_lowFilter.processLow(pLowInput, pOutput, numSamples);
        crossfade(pOutput, pLowInput, numSamples, pState->m_lowActive, lowActive);
    } else if (!processHigh && pOutput != pInput) {
        SampleUtil::copy(pOutput, pInput, numSamples);
    }

    pState->m_highActive = highActive;
    pState->m_lowActive = lowActive;
}
