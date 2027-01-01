#include "save_io_fixture.hpp"
#include "slrr/video_cinepak.hpp"
#include "slrr/host_audio.hpp"
#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>
#include "slrr/video_frame.hpp"
#include <fstream>
#include "slrr/video_fmv.hpp"
#include "slrr/render_backend.hpp"
#include "slrr/mainloop.hpp"
#ifdef _WIN32
#include <vfw.h>
#endif
#include <algorithm>
#include <string_view>
#include <sstream>

using namespace slrr;
namespace {
using Bytes = std::vector<uint8_t>;

void put(Bytes& bytes, size_t at, uint32_t value) {
  for (int i = 0; i < 4; ++i) bytes[at + i] = uint8_t(value >> (i * 8));
}

Bytes tag(std::string_view code) {
  return {code.begin(), code.end()};
}

void append(Bytes& to, std::string_view id, const Bytes& body) {
  const size_t start = to.size();
  to.insert(to.end(), id.begin(), id.end());
  to.resize(start + 8);
  put(to, start + 4, uint32_t(body.size()));
  to.insert(to.end(), body.begin(), body.end());
  if (body.size() % 2) to.push_back(0);
}

// A small RIFF file with two real Cinepak frames. PCM silence exercises
// the mixer and odd-sized chunk padding without platform codec libraries.
void movie(const fs::path& path, const Bytes& key, const Bytes& inter,
           int channels = 0, int bits = 0, int samples = 0) {
  auto header = tag("hdrl"), video = tag("strl"), frames = tag("movi");
  auto stream = tag("vidscvid");
  stream.resize(56);
  put(stream, 20, 1);
  put(stream, 24, 20);
  put(stream, 32, 2);
  append(video, "strh", stream);
  Bytes bitmap(40);
  put(bitmap, 0, 40);
  put(bitmap, 4, 8);
  put(bitmap, 8, 4);
  put(bitmap, 12, 1 | (24 << 16));
  std::copy_n("cvid", 4, bitmap.begin() + 16);
  append(video, "strf", bitmap);
  append(header, "LIST", video);
  append(frames, "00dc", key);
  append(frames, "00dc", inter);
  if (channels) {
    auto audio = tag("strl"), sound = tag("auds");
    const int block = channels * bits / 8;
    sound.resize(56);
    put(sound, 20, block);
    put(sound, 24, 8000 * block);
    put(sound, 32, samples);
    put(sound, 44, block);
    append(audio, "strh", sound);
    Bytes wave(16);
    put(wave, 0, 1 | (channels << 16));
    put(wave, 4, 8000);
    put(wave, 8, 8000 * block);
    put(wave, 12, block | (bits << 16));
    append(audio, "strf", wave);
    append(header, "LIST", audio);
    append(frames, "01wb", Bytes(block * samples, bits == 8 ? 128 : 0));
  }
  auto avi = tag("AVI ");
  append(avi, "LIST", header);
  append(avi, "LIST", frames);
  Bytes riff;
  append(riff, "RIFF", avi);
  std::ofstream out(path, std::ios::binary);
  SLRR_REQUIRE(out.write(reinterpret_cast<const char*>(riff.data()), riff.size()));
}
}  // namespace

int main(int argc, char** argv) {
 try {
  const std::vector<uint8_t> sample={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
  std::vector<uint8_t> output;
  SLRR_REQUIRE(video_copy_rgb32(sample,2,-2,output) && output==sample);
  SLRR_REQUIRE(video_copy_rgb32(sample,2,2,output));
  SLRR_REQUIRE(output==std::vector<uint8_t>({9,10,11,12,13,14,15,16,1,2,3,4,5,6,7,8}));
  const auto previous=output;
  SLRR_REQUIRE(!video_copy_rgb32(std::span<const uint8_t>(sample.data(),15),2,2,output));
  SLRR_REQUIRE(output==previous);
  SLRR_REQUIRE(!video_copy_rgb32({},2,2,output) && output==previous);
  for (auto [w,h]:{std::pair{0,2},std::pair{-1,2},std::pair{1,0},std::pair{1,INT32_MIN},std::pair{INT32_MAX,INT32_MAX}})
    SLRR_REQUIRE(!video_rgb32_bytes(w,h) && !video_copy_rgb32(sample,w,h,output));
  auto extended=sample;extended.push_back(99);
  SLRR_REQUIRE(video_copy_rgb32(extended,2,-2,output) && output==sample);
  std::puts("PASS top-down/bottom-up RGB32; short samples preserve output; invalid/overflow dimensions rejected");
  // Cinepak frames of 8x4 pixels: two 4x4 blocks in one strip.
  auto chunk=[](uint8_t id,std::vector<uint8_t> body){
    const auto n=body.size()+4;body.insert(body.begin(),{id,uint8_t(n>>16),uint8_t(n>>8),uint8_t(n)});return body;};
  auto cvid=[&](std::vector<uint8_t> chunks){
    auto strip=chunks;const auto s=strip.size()+12;
    strip.insert(strip.begin(),{0x10,uint8_t(s>>16),uint8_t(s>>8),uint8_t(s),0,0,0,0,0,4,0,8});
    const auto n=strip.size()+10;
    strip.insert(strip.begin(),{0,uint8_t(n>>16),uint8_t(n>>8),uint8_t(n),0,8,0,4,0,1});return strip;};
  auto cat=[](std::vector<uint8_t> a,const std::vector<uint8_t>& b){a.insert(a.end(),b.begin(),b.end());return a;};
  // V1 entries 0 (Y 100, U 10, V -20) and 1 (grey 200 when chroma is 0); all-V1 vectors 0, 1.
  const auto key=cvid(cat(chunk(0x23,{0xC0,0,0,0,100,100,100,100,10,0xEC,200,200,200,200,0,0}),chunk(0x32,{0,1})));
  // Inter: block 0 skipped, block 1 takes V1 entry 0.
  const auto inter=cvid(chunk(0x31,{0x40,0,0,0,0}));
  // Grey V4 entry 0 (10,20,30,40); block 0 uses V4, block 1 V1 entry 1.
  const auto mixed=cvid(cat(chunk(0x25,{0x80,0,0,0,10,20,30,40}),chunk(0x30,{0x80,0,0,0,0,0,0,0,1})));
  auto pixel=[](const std::vector<uint8_t>& bgra,int x,int y){const auto* p=&bgra[(y*8+x)*4];return std::vector<uint8_t>(p,p+4);};
  const std::vector<uint8_t> colour={120,115,60,255},grey={200,200,200,255};
  CinepakDecoder decoder;decoder.reset();std::vector<uint8_t> image;
  SLRR_REQUIRE(decoder.decode(key,8,4,image) && image.size()==8*4*4);
  SLRR_REQUIRE(pixel(image,0,0)==colour && pixel(image,3,3)==colour && pixel(image,4,0)==grey && pixel(image,7,3)==grey);
  SLRR_REQUIRE(decoder.decode(inter,8,4,image) && pixel(image,0,0)==colour && pixel(image,4,0)==colour && pixel(image,7,3)==colour);
  SLRR_REQUIRE(decoder.decode(mixed,8,4,image) && pixel(image,0,0)==std::vector<uint8_t>({10,10,10,255}) &&
               pixel(image,1,0)==std::vector<uint8_t>({20,20,20,255}) && pixel(image,0,1)==std::vector<uint8_t>({30,30,30,255}) &&
               pixel(image,3,3)==std::vector<uint8_t>({40,40,40,255}) && pixel(image,5,2)==grey);
  const auto before_bad=image;
  SLRR_REQUIRE(!decoder.decode(std::span<const uint8_t>(key.data(),9),8,4,image) && image==before_bad);
  SLRR_REQUIRE(!decoder.decode(key,8,0,image));
  std::puts("PASS Cinepak V1/V4 codebooks, YUV colour, skipped inter blocks and malformed frames");
  Fixture f;
  // Exercise cancellation inside playback. Keep the Windows codec test for
  // interactive runs and use a portable silent Cinepak movie in CI.
  const auto movies=f.root/"Data/FMV";fs::create_directories(movies);
#ifdef _WIN32
  const bool headless = argc > 1 && std::string_view(argv[1]) == "--headless";
  if (!headless) {
    AVIFileInit();
    PAVIFILE avi=nullptr;PAVISTREAM stream=nullptr;
    SLRR_REQUIRE(AVIFileOpenW(&avi,(movies/"Activision.avi").c_str(),OF_CREATE|OF_WRITE,nullptr)==0);
    AVISTREAMINFOW info{};info.fccType=streamtypeVIDEO;info.dwScale=1;info.dwRate=1;
    info.dwSuggestedBufferSize=16;SetRect(&info.rcFrame,0,0,2,2);
    SLRR_REQUIRE(AVIFileCreateStreamW(avi,&stream,&info)==0);
    BITMAPINFOHEADER bitmap{};bitmap.biSize=sizeof(bitmap);bitmap.biWidth=2;bitmap.biHeight=2;
    bitmap.biPlanes=1;bitmap.biBitCount=32;bitmap.biCompression=BI_RGB;bitmap.biSizeImage=16;
    SLRR_REQUIRE(AVIStreamSetFormat(stream,0,&bitmap,sizeof(bitmap))==0);
    uint8_t pixels[16]{};
    for(int i=0;i<5;++i)SLRR_REQUIRE(AVIStreamWrite(stream,i,1,pixels,16,AVIIF_KEYFRAME,nullptr,nullptr)==0);
    AVIStreamRelease(stream);AVIFileRelease(avi);
    AVIFileExit();
  } else
#endif
  {
    movie(movies/"Activision.avi", key, inter);
  }
  const auto cinepak_path = movies / "Cinepak.avi";
  movie(cinepak_path, key, inter, 2, 16, 800);
  movie(movies / "Mono8.avi", key, inter, 1, 8, 8001);
  {
    std::ifstream file(cinepak_path,std::ios::binary);AviCinepakInfo index;
    SLRR_REQUIRE(avi_read_cinepak(file,index) && index.width==8 && index.height==4 && index.frames.size()==2 &&
                 index.frame_seconds==0.05 && index.audio_channels==2 && index.audio_rate==8000 && index.audio_bits==16 &&
                 !index.audio.empty());
    std::istringstream malformed("RIFF....AVI ");
    SLRR_REQUIRE(!avi_read_cinepak(malformed, index));
#ifdef _WIN32
    if (!headless) {
      std::ifstream plain(movies/"Activision.avi",std::ios::binary);
      SLRR_REQUIRE(!avi_read_cinepak(plain,index));
    }
#endif
  }
  auto mixer=host_audio_acquire();SLRR_REQUIRE(mixer);
  SLRR_REQUIRE(MIX_SetMixerGain(mixer->fmv,0));
  video_fmv_set_game_root(f.root.string());
  SLRR_REQUIRE(video_fmv_open("Data\\FMV\\Cinepak.avi",1,0)==0 && video_fmv_is_playing());
  SLRR_REQUIRE(video_fmv_audio_running()&&video_fmv_audio_stream_count()==1);
  SLRR_REQUIRE(cinepak_fmv_audio_track()&&MIX_TrackPlaying(cinepak_fmv_audio_track()));
  video_fmv_pump();
  SLRR_REQUIRE(video_fmv_frame_ready() && video_fmv_width()==8 && video_fmv_height()==4 && video_fmv_frame_serial()==1);
  SLRR_REQUIRE(std::vector<uint8_t>(video_fmv_bgra(),video_fmv_bgra()+16)==cat(cat(colour,colour),cat(colour,colour)));
  for(int i=0;i<400 && video_fmv_is_playing();++i){video_fmv_pump();SDL_Delay(5);}
  SLRR_REQUIRE(!video_fmv_is_playing());
  video_fmv_close();
  SLRR_REQUIRE(!cinepak_fmv_audio_track());
  SLRR_REQUIRE(video_fmv_open("Data\\FMV\\Cinepak.avi",1,1)==0);
  const auto loop_serial=video_fmv_frame_serial();
  for(int i=0;i<400;++i){
    video_fmv_pump();
    if(video_fmv_frame_serial()>loop_serial+4&&video_fmv_audio_running())break;
    SDL_Delay(5);
  }
  SLRR_REQUIRE(video_fmv_is_playing()&&video_fmv_audio_running()&&video_fmv_frame_serial()>loop_serial+4);
  SLRR_REQUIRE(cinepak_fmv_audio_track()&&MIX_TrackPlaying(cinepak_fmv_audio_track()));
  video_fmv_close();
  SLRR_REQUIRE(!video_fmv_audio_running()&&!cinepak_fmv_audio_track());
  SLRR_REQUIRE(video_fmv_open("Data\\FMV\\Cinepak.avi",1,0)==0);
  SDL_Delay(250);video_fmv_pump(); // Audio can end between widely spaced pumps.
  SLRR_REQUIRE(!video_fmv_is_playing());
  SLRR_REQUIRE(video_fmv_open("Data\\FMV\\Mono8.avi",1,0)==0);
  MIX_Audio* pcm_sound=cinepak_fmv_audio_track()?MIX_GetTrackAudio(cinepak_fmv_audio_track()):nullptr;
  SDL_AudioSpec pcm_spec{};
  // 8 kHz PCM is upsampled linearly to the mixer rate (#389); every frame is kept.
  SLRR_REQUIRE(pcm_sound&&MIX_GetAudioFormat(pcm_sound,&pcm_spec)&&pcm_spec.freq==host_audio_mixer_rate(mixer->fmv)&&
               pcm_spec.channels==1&&pcm_spec.format==SDL_AUDIO_F32&&
               uint64_t(MIX_GetAudioDuration(pcm_sound))==host_audio_output_frames(mixer->fmv,8001,8000));
  video_fmv_pump();SDL_Delay(150);video_fmv_pump();
  SLRR_REQUIRE(video_fmv_is_playing()&&video_fmv_audio_running()); // Audio outlasts the two video frames.
  for(int i=0;i<400&&video_fmv_is_playing();++i){video_fmv_pump();SDL_Delay(5);}
  SLRR_REQUIRE(!video_fmv_is_playing());
  SLRR_REQUIRE(video_fmv_open("Data\\FMV\\Mono8.avi",1,0)==0);
  const auto stopped_serial=video_fmv_frame_serial();
  SLRR_REQUIRE(MIX_StopAllTracks(mixer->fmv,0)); // Inject an early track stop.
  video_fmv_pump();SLRR_REQUIRE(video_fmv_is_playing()&&video_fmv_frame_serial()==stopped_serial+1);
  for(int i=0;i<400&&video_fmv_is_playing();++i){video_fmv_pump();SDL_Delay(5);}
  SLRR_REQUIRE(!video_fmv_is_playing());video_fmv_close();
  std::puts("PASS Cinepak SDL_mixer stereo16/odd mono8 PCM, loop restart, EOF/cancel and continuous clock after channel failure");
  int playback_ticks=0;
  const auto active_played=video_fmv_play_boot_intros(0,[&](){return ++playback_ticks<2;});
  SLRR_REQUIRE(active_played==1 && playback_ticks==2 && !video_fmv_is_playing() && !video_fmv_block_osd());
  std::puts("PASS cancellation during a silent AVI stops playback and skips later intros");
#ifdef _WIN32
  if (headless) return 0;
  auto backend=create_render_backend(RenderBackendKind::Bgfx);
  SLRR_REQUIRE(backend && backend->open(320,240,"OpenSLRR shutdown test"));
  auto hwnd=static_cast<HWND>(bgfx_native_hwnd(*backend));
  SLRR_REQUIRE(hwnd && IsWindow(hwnd));
  ShowWindow(hwnd,SW_HIDE);
  SendMessageW(hwnd,WM_CLOSE,0,0);
  SLRR_REQUIRE(backend->quit_requested() && IsWindow(hwnd));
  const auto frame=mainloop_frame(f.vm,*backend,f.sections,1.0/60.0);
  SLRR_REQUIRE(frame.quit && IsWindow(hwnd));
  int ticks=0;
  const auto played=video_fmv_play_boot_intros(0,[&](){++ticks;return !backend->quit_requested();});
  SLRR_REQUIRE(played==0 && ticks==1 && !video_fmv_block_osd());
  backend->close();
  SLRR_REQUIRE(!IsWindow(hwnd) && !backend->ready());
  backend->close();
  std::puts("PASS WM_CLOSE retains HWND until backend close; quit frame returns; close is repeatable");
#endif
 } catch(const std::exception& error) {
  video_fmv_close();
  std::fprintf(stderr,"video_safety: %s\n",error.what());return 1;
 }
}
