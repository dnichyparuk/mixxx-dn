#pragma once

#include "effects/backends/effectprocessor.h"
#include "engine/filters/enginefiltersvf.h"
#include "util/class.h"
#include "util/samplebuffer.h"
#include "util/types.h"

struct FilterGroupState : public EffectState {
    FilterGroupState(const mixxx::EngineParameters& engineParameters);
    ~FilterGroupState() override = default;

    mixxx::SampleBuffer m_buffer;
    EngineFilterSvf m_lowFilter;
    EngineFilterSvf m_highFilter;
    /// Whether the filter was heard at the end of the last buffer
    bool m_lowActive;
    bool m_highActive;
};

class FilterEffect : public EffectProcessorImpl<FilterGroupState> {
  public:
    FilterEffect() = default;
    ~FilterEffect() override = default;

    static QString getId();
    static EffectManifestPointer getManifest();

    void loadEngineEffectParameters(
            const QMap<QString, EngineEffectParameterPointer>& parameters) override;

    void processChannel(
            FilterGroupState* pState,
            const CSAMPLE* pInput,
            CSAMPLE* pOutput,
            const mixxx::EngineParameters& engineParameters,
            const EffectEnableState enableState,
            const GroupFeatureState& groupFeatures) override;

  private:
    QString debugString() const {
        return getId();
    }

    EngineEffectParameterPointer m_pLPF;
    EngineEffectParameterPointer m_pQ;
    EngineEffectParameterPointer m_pHPF;

    DISALLOW_COPY_AND_ASSIGN(FilterEffect);
};
