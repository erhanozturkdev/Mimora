#pragma once

#include <onnxruntime_cxx_api.h>

namespace mimora {

// Microsoft's builds of ONNX Runtime report their use through Windows unless told not to. The
// privacy policy says that Mimora sends nothing, so every environment has to come from here.
inline Ort::Env makeQuietEnv() {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "mimora"};
    env.DisableTelemetryEvents();
    return env;
}

}  // namespace mimora
