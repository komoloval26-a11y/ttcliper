#include "media.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <opencv2/imgproc.hpp>

#include "logger.h"
#include "util.h"

namespace tiktokcliper {
namespace {

struct FormatContextDeleter {
    void operator()(AVFormatContext* ctx) const {
        if (ctx) avformat_close_input(&ctx);
    }
};
struct CodecContextDeleter {
    void operator()(AVCodecContext* ctx) const {
        if (ctx) avcodec_free_context(&ctx);
    }
};
struct FrameDeleter {
    void operator()(AVFrame* frame) const {
        if (frame) av_frame_free(&frame);
    }
};
struct PacketDeleter {
    void operator()(AVPacket* packet) const {
        if (packet) av_packet_free(&packet);
    }
};
struct SwrDeleter {
    void operator()(SwrContext* ctx) const {
        if (ctx) swr_free(&ctx);
    }
};
struct SwsDeleter {
    void operator()(SwsContext* ctx) const {
        if (ctx) sws_freeContext(ctx);
    }
};

using FormatPtr = std::unique_ptr<AVFormatContext, FormatContextDeleter>;
using CodecPtr = std::unique_ptr<AVCodecContext, CodecContextDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;
using SwrPtr = std::unique_ptr<SwrContext, SwrDeleter>;
using SwsPtr = std::unique_ptr<SwsContext, SwsDeleter>;

bool cancelled(std::atomic<bool>* cancel) {
    return cancel && cancel->load();
}

bool open_input(const std::filesystem::path& path, FormatPtr& format, std::string* error) {
    AVFormatContext* raw = nullptr;
    const std::string native = path_to_utf8(path);
    const int result = avformat_open_input(&raw, native.c_str(), nullptr, nullptr);
    if (result < 0) {
        if (error) *error = "не удалось открыть видео: " + ffmpeg_error_string(result);
        return false;
    }
    format.reset(raw);
    if (avformat_find_stream_info(format.get(), nullptr) < 0) {
        if (error) *error = "не удалось прочитать информацию о потоках";
        return false;
    }
    return true;
}

bool open_codec(AVFormatContext* format, int stream_index, CodecPtr& codec, std::string* error) {
    AVStream* stream = format->streams[stream_index];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder) {
        if (error) *error = "FFmpeg не нашёл декодер для потока";
        return false;
    }
    codec.reset(avcodec_alloc_context3(decoder));
    if (!codec) {
        if (error) *error = "не удалось выделить контекст декодера";
        return false;
    }
    if (avcodec_parameters_to_context(codec.get(), stream->codecpar) < 0) {
        if (error) *error = "не удалось скопировать параметры кодека";
        return false;
    }
    codec->pkt_timebase = stream->time_base;
    if (avcodec_open2(codec.get(), decoder, nullptr) < 0) {
        if (error) *error = "не удалось открыть декодер";
        return false;
    }
    return true;
}

double format_duration(AVFormatContext* format) {
    if (!format) return 0.0;
    if (format->duration > 0) {
        return static_cast<double>(format->duration) / AV_TIME_BASE;
    }
    double best = 0.0;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        AVStream* stream = format->streams[i];
        if (stream->duration > 0) {
            best = std::max(best, stream->duration * av_q2d(stream->time_base));
        }
    }
    return best;
}

double packet_seconds(const AVPacket* packet, const AVStream* stream, double fallback) {
    if (!packet) return fallback;
    if (packet->pts != AV_NOPTS_VALUE) {
        return packet->pts * av_q2d(stream->time_base);
    }
    if (packet->dts != AV_NOPTS_VALUE) {
        return packet->dts * av_q2d(stream->time_base);
    }
    return fallback;
}

void write_u16(std::ofstream& out, std::uint16_t value) {
    out.put(static_cast<char>(value & 0xff));
    out.put(static_cast<char>((value >> 8) & 0xff));
}

void write_u32(std::ofstream& out, std::uint32_t value) {
    out.put(static_cast<char>(value & 0xff));
    out.put(static_cast<char>((value >> 8) & 0xff));
    out.put(static_cast<char>((value >> 16) & 0xff));
    out.put(static_cast<char>((value >> 24) & 0xff));
}

void patch_u32(std::ofstream& out, std::streamoff offset, std::uint32_t value) {
    out.seekp(offset);
    write_u32(out, value);
}

class WavWriter {
public:
    bool open(const std::filesystem::path& path, int sample_rate) {
        std::error_code ec;
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        stream_.open(path, std::ios::binary | std::ios::trunc);
        if (!stream_) return false;
        path_ = path;
        sample_rate_ = sample_rate;
        stream_.write("RIFF", 4);
        write_u32(stream_, 0);
        stream_.write("WAVEfmt ", 8);
        write_u32(stream_, 16);
        write_u16(stream_, 1);
        write_u16(stream_, 1);
        write_u32(stream_, static_cast<std::uint32_t>(sample_rate));
        write_u32(stream_, static_cast<std::uint32_t>(sample_rate * 2));
        write_u16(stream_, 2);
        write_u16(stream_, 16);
        stream_.write("data", 4);
        write_u32(stream_, 0);
        return static_cast<bool>(stream_);
    }

    void write_samples(const float* samples, int count) {
        if (!stream_.is_open() || count <= 0) return;
        std::vector<std::int16_t> pcm(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i) {
            const float sample = std::clamp(samples[i], -1.0f, 1.0f);
            pcm[static_cast<std::size_t>(i)] = static_cast<std::int16_t>(
                std::lrint(sample * 32767.0f));
        }
        stream_.write(reinterpret_cast<const char*>(pcm.data()),
                      static_cast<std::streamsize>(pcm.size() * sizeof(std::int16_t)));
        data_bytes_ += static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
    }

    void close() {
        if (!stream_.is_open()) return;
        stream_.flush();
        patch_u32(stream_, 4, 36 + data_bytes_);
        patch_u32(stream_, 40, data_bytes_);
        stream_.close();
        if (!stream_) {
            std::error_code ec;
            std::filesystem::remove(path_, ec);
        }
    }

    ~WavWriter() { close(); }

private:
    std::ofstream stream_;
    std::filesystem::path path_;
    int sample_rate_ = 16000;
    std::uint32_t data_bytes_ = 0;
};

} // namespace

std::string ffmpeg_error_string(int error_code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(error_code, buffer, sizeof(buffer));
    return buffer;
}

double probe_media_duration(const std::filesystem::path& path) {
    FormatPtr format;
    std::string error;
    if (!open_input(path, format, &error)) {
        LOG_WARN(error);
        return 0.0;
    }
    return format_duration(format.get());
}

bool analyze_audio_stream(const std::filesystem::path& path,
                          int target_sample_rate,
                          const std::filesystem::path& wav_out,
                          AudioAnalysis& out,
                          ProgressFn progress,
                          std::atomic<bool>* cancel,
                          std::string* error) {
    out = {};
    out.sample_rate = target_sample_rate;
    FormatPtr format;
    if (!open_input(path, format, error)) return false;

    const int stream_index = av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (stream_index < 0) {
        out.has_audio = false;
        if (error) *error = "в видео нет аудиодорожки";
        return true;
    }
    AVStream* stream = format->streams[stream_index];
    CodecPtr codec;
    if (!open_codec(format.get(), stream_index, codec, error)) return false;

    SwrContext* swr_raw = nullptr;
    AVChannelLayout out_layout;
    av_channel_layout_default(&out_layout, 1);
    const int swr_result = swr_alloc_set_opts2(
        &swr_raw, &out_layout, AV_SAMPLE_FMT_FLT, target_sample_rate,
        &codec->ch_layout, codec->sample_fmt, codec->sample_rate, 0, nullptr);
    av_channel_layout_uninit(&out_layout);
    if (swr_result < 0 || !swr_raw) {
        if (error) *error = "не удалось создать ресемплер аудио";
        return false;
    }
    SwrPtr swr(swr_raw);
    if (swr_init(swr.get()) < 0) {
        if (error) *error = "не удалось инициализировать ресемплер аудио";
        return false;
    }

    out.duration = format_duration(format.get());
    out.has_audio = true;
    WavWriter wav;
    const bool want_wav = !wav_out.empty() && wav.open(wav_out, target_sample_rate);
    if (!wav_out.empty() && !want_wav) {
        LOG_WARN("Не удалось создать WAV для whisper: ", path_to_utf8(wav_out));
    }

    FramePtr frame(av_frame_alloc());
    PacketPtr packet(av_packet_alloc());
    if (!frame || !packet) {
        if (error) *error = "не удалось выделить буферы FFmpeg";
        return false;
    }

    std::vector<double> sum_sq(1, 0.0);
    std::vector<double> crossings(1, 0.0);
    std::vector<double> samples_per_sec(1, 0.0);
    std::int64_t sample_index = 0;
    bool have_prev = false;
    bool prev_positive = false;
    double last_progress_time = -10.0;

    auto ensure_second = [&](std::size_t second) {
        if (sum_sq.size() <= second) {
            sum_sq.resize(second + 1, 0.0);
            crossings.resize(second + 1, 0.0);
            samples_per_sec.resize(second + 1, 0.0);
        }
    };

    auto process_samples = [&](const float* samples, int count) {
        if (count <= 0) return;
        for (int i = 0; i < count; ++i) {
            const std::size_t second = static_cast<std::size_t>(
                std::max<std::int64_t>(0, sample_index) / target_sample_rate);
            ensure_second(second);
            const float sample = samples[i];
            sum_sq[second] += static_cast<double>(sample) * sample;
            samples_per_sec[second] += 1.0;
            const bool positive = sample >= 0.0f;
            if (have_prev && positive != prev_positive) crossings[second] += 1.0;
            prev_positive = positive;
            have_prev = true;
            ++sample_index;
        }
        if (want_wav) wav.write_samples(samples, count);
    };

    std::vector<float> converted;
    std::vector<const std::uint8_t*> input_planes;
    auto drain_frames = [&]() {
        while (avcodec_receive_frame(codec.get(), frame.get()) == 0) {
            const int capacity = swr_get_out_samples(swr.get(), frame->nb_samples);
            if (capacity > 0) {
                converted.resize(static_cast<std::size_t>(capacity));
                std::uint8_t* output[1] = {
                    reinterpret_cast<std::uint8_t*>(converted.data())};
                const int channels = std::max(1, frame->ch_layout.nb_channels);
                input_planes.assign(static_cast<std::size_t>(channels), nullptr);
                for (int channel = 0; channel < channels; ++channel) {
                    input_planes[static_cast<std::size_t>(channel)] =
                        frame->extended_data[channel];
                }
                const int got = swr_convert(swr.get(), output, capacity,
                                            input_planes.data(), frame->nb_samples);
                if (got > 0) process_samples(converted.data(), got);
            }
            av_frame_unref(frame.get());
        }
    };

    bool read_error = false;
    auto send_packet = [&](AVPacket* pkt) {
        int result = avcodec_send_packet(codec.get(), pkt);
        if (result == AVERROR(EAGAIN)) {
            drain_frames();
            result = avcodec_send_packet(codec.get(), pkt);
        }
        if (result < 0 && result != AVERROR_EOF) {
            if (!read_error) {
                LOG_WARN("Ошибка декодирования аудио: ", ffmpeg_error_string(result));
            }
            read_error = true;
        } else {
            drain_frames();
        }
    };
    while (av_read_frame(format.get(), packet.get()) >= 0) {
        if (cancelled(cancel)) {
            if (error) *error = "анализ аудио отменён";
            return false;
        }
        if (packet->stream_index == stream_index) {
            send_packet(packet.get());
            if (progress && out.duration > 0.0) {
                const double seconds = packet_seconds(packet.get(), stream,
                    static_cast<double>(sample_index) / target_sample_rate);
                if (seconds - last_progress_time >= 1.0) {
                    last_progress_time = seconds;
                    const int percent = std::clamp(
                        static_cast<int>(seconds * 100.0 / out.duration), 0, 100);
                    progress(percent, "аудиоэнергия " + std::to_string(percent) + "%");
                }
            }
        }
        av_packet_unref(packet.get());
    }

    send_packet(nullptr);
    // Flush the resampler's internal delay into the WAV and RMS accumulators.
    for (;;) {
        const int capacity = 4096;
        converted.resize(static_cast<std::size_t>(capacity));
        std::uint8_t* output[1] = {reinterpret_cast<std::uint8_t*>(converted.data())};
        const int got = swr_convert(swr.get(), output, capacity, nullptr, 0);
        if (got <= 0) break;
        process_samples(converted.data(), got);
    }
    wav.close();
    out.has_audio = true;

    if (!read_error) {
        out.rms_per_sec.resize(sum_sq.size(), 0.0);
        out.zcr_per_sec.resize(sum_sq.size(), 0.0);
        for (std::size_t i = 0; i < sum_sq.size(); ++i) {
            if (samples_per_sec[i] > 0.0) {
                out.rms_per_sec[i] = std::sqrt(sum_sq[i] / samples_per_sec[i]);
                out.zcr_per_sec[i] = crossings[i] / samples_per_sec[i];
            }
        }
        // Drop an empty trailing second.
        while (!out.rms_per_sec.empty() && out.rms_per_sec.back() == 0.0 &&
               out.zcr_per_sec.back() == 0.0) {
            out.rms_per_sec.pop_back();
            out.zcr_per_sec.pop_back();
        }
        if (out.duration <= 0.0) out.duration = static_cast<double>(out.rms_per_sec.size());
    }
    if (progress) progress(100, "аудиоэнергия готова");
    return true;
}

bool analyze_motion_stream(const std::filesystem::path& path,
                           int width,
                           int height,
                           int sample_fps,
                           MotionAnalysis& out,
                           ProgressFn progress,
                           std::atomic<bool>* cancel,
                           std::string* error) {
    out = {};
    out.sample_fps = std::max(1, sample_fps);
    FormatPtr format;
    if (!open_input(path, format, error)) return false;
    const int stream_index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (stream_index < 0) {
        if (error) *error = "в видео нет видеопотока";
        return false;
    }
    AVStream* stream = format->streams[stream_index];
    CodecPtr codec;
    if (!open_codec(format.get(), stream_index, codec, error)) return false;

    const int src_width = codec->width;
    const int src_height = codec->height;
    if (src_width <= 0 || src_height <= 0) {
        if (error) *error = "не удалось определить разрешение видео";
        return false;
    }
    SwsContext* sws_raw = sws_getContext(src_width, src_height, codec->pix_fmt,
        width, height, AV_PIX_FMT_BGR24, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws_raw) {
        if (error) *error = "не удалось создать конвертер кадров";
        return false;
    }
    SwsPtr sws(sws_raw);

    out.duration = format_duration(format.get());
    out.has_video = true;

    struct SecondAccum {
        double motion_sum = 0.0;
        double sharpness_sum = 0.0;
        std::int64_t count = 0;
    };
    std::vector<SecondAccum> accum(std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(out.duration)) + 2));

    FramePtr frame(av_frame_alloc());
    PacketPtr packet(av_packet_alloc());
    if (!frame || !packet) {
        if (error) *error = "не удалось выделить буферы FFmpeg";
        return false;
    }
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3);
    std::uint8_t* destination[4] = {rgb.data(), nullptr, nullptr, nullptr};
    const int destination_linesize[4] = {width * 3, 0, 0, 0};
    cv::Mat previous_gray;
    double next_sample_time = 0.0;
    double last_progress_time = -10.0;
    std::int64_t frame_counter = 0;

    auto process_frame = [&]() {
        double seconds = 0.0;
        if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
            seconds = frame->best_effort_timestamp * av_q2d(stream->time_base);
        } else if (frame->pts != AV_NOPTS_VALUE) {
            seconds = frame->pts * av_q2d(stream->time_base);
        } else {
            const double fps = (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
                ? av_q2d(stream->avg_frame_rate) : 30.0;
            seconds = static_cast<double>(frame_counter) / std::max(1.0, fps);
        }
        ++frame_counter;
        if (seconds + 1e-6 < next_sample_time) {
            av_frame_unref(frame.get());
            return;
        }
        next_sample_time = seconds + 1.0 / std::max(1, sample_fps);

        if (sws_scale(sws.get(), frame->data, frame->linesize, 0, src_height,
                      destination, destination_linesize) <= 0) {
            av_frame_unref(frame.get());
            return;
        }
        const cv::Mat bgr(height, width, CV_8UC3, rgb.data(), destination_linesize[0]);
        cv::Mat gray;
        cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
        double motion = 0.0;
        if (!previous_gray.empty()) {
            cv::Mat diff;
            cv::absdiff(gray, previous_gray, diff);
            motion = cv::mean(diff)[0] / 255.0;
        }
        cv::Mat laplacian;
        cv::Laplacian(gray, laplacian, CV_64F);
        cv::Scalar mean;
        cv::Scalar stddev;
        cv::meanStdDev(laplacian, mean, stddev);
        const double sharpness = stddev[0] * stddev[0];
        previous_gray = gray.clone();

        const std::size_t second = static_cast<std::size_t>(std::max(0.0, seconds));
        if (second >= accum.size()) accum.resize(second + 1);
        accum[second].motion_sum += motion;
        accum[second].sharpness_sum += sharpness;
        accum[second].count += 1;
        av_frame_unref(frame.get());
    };

    auto drain_frames = [&]() {
        while (avcodec_receive_frame(codec.get(), frame.get()) == 0) {
            process_frame();
        }
    };

    bool warned_decode = false;
    auto send_packet = [&](AVPacket* pkt) {
        int result = avcodec_send_packet(codec.get(), pkt);
        if (result == AVERROR(EAGAIN)) {
            drain_frames();
            result = avcodec_send_packet(codec.get(), pkt);
        }
        if (result < 0 && result != AVERROR_EOF) {
            if (!warned_decode) {
                LOG_WARN("Ошибка декодирования видео: ", ffmpeg_error_string(result),
                         " (кодек ", avcodec_get_name(codec->codec_id),
                         "; движение будет оценено как нулевое)");
                warned_decode = true;
            }
        } else {
            drain_frames();
        }
    };

    while (av_read_frame(format.get(), packet.get()) >= 0) {
        if (cancelled(cancel)) {
            if (error) *error = "анализ движения отменён";
            return false;
        }
        if (packet->stream_index == stream_index) {
            send_packet(packet.get());
            if (progress && out.duration > 0.0) {
                const double seconds = packet_seconds(packet.get(), stream,
                    static_cast<double>(frame_counter) / std::max(1.0, av_q2d(stream->avg_frame_rate)));
                if (seconds - last_progress_time >= 1.0) {
                    last_progress_time = seconds;
                    const int percent = std::clamp(
                        static_cast<int>(seconds * 100.0 / out.duration), 0, 100);
                    progress(percent, "motion " + std::to_string(percent) + "%");
                }
            }
        }
        av_packet_unref(packet.get());
    }
    send_packet(nullptr);

    out.motion_per_sec.resize(accum.size(), 0.0);
    out.sharpness_per_sec.resize(accum.size(), 0.0);
    for (std::size_t i = 0; i < accum.size(); ++i) {
        if (accum[i].count > 0) {
            out.motion_per_sec[i] = accum[i].motion_sum / static_cast<double>(accum[i].count);
            out.sharpness_per_sec[i] = accum[i].sharpness_sum / static_cast<double>(accum[i].count);
        }
    }
    while (!out.motion_per_sec.empty() && out.motion_per_sec.back() == 0.0) {
        out.motion_per_sec.pop_back();
        out.sharpness_per_sec.pop_back();
    }
    if (out.duration <= 0.0) out.duration = static_cast<double>(out.motion_per_sec.size());
    if (progress) progress(100, "motion готов");
    return true;
}

} // namespace tiktokcliper
