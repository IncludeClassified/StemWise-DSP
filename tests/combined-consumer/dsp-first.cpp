#include <native_engine/dsp/TimePitchProcessor.h>
#include <LateStemMixer.h>
int main(){stemwise::audio::LateStemMixer mixer(48000); stemwise::audio::engine::TimePitchProcessor processor(48000,256); return processor.setControls(1.0F,0.0F)?0:1;}
