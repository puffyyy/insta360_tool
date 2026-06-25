#include <iostream>
#include <thread>
#include <regex>
#include <opencv2/opencv.hpp>

#include "camera/camera.h"
#include "camera/photography_settings.h"
#include "camera/device_discovery.h"
#include "camera/ins_types.h"

#include "stream/stream_delegate.h"
#include "stream/stream_types.h"

#include <ros/ros.h>
#include <ros/console.h>
#include <std_msgs/String.h>
#include <image_transport/image_transport.h>
#include <cv_bridge/cv_bridge.h>
#include <sensor_msgs/image_encodings.h>
#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/highgui/highgui.hpp>

#include <atomic>
#include <signal.h>

#include <ins_realtime_stitcher.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixfmt.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

std::atomic<bool> shutdown_requested(false);
void signal_handler(int signal) {
    if (signal == SIGINT) {
        shutdown_requested = true;
    }
}

class TestStreamDelegate : public ins_camera::StreamDelegate {
private:
    int64_t last_timestamp = 0;
    AVCodec* codec;
    AVCodecContext* codecCtx;
    AVFrame* avFrame;
    AVPacket* pkt;
    struct SwsContext* img_convert_ctx;

    ros::NodeHandle nh;
    ros::Publisher image_pub;
    
    std::shared_ptr<ins::RealTimeStitcher> stitcher_;

public:
    // 构造函数增加 stitcher 参数
    TestStreamDelegate(std::shared_ptr<ins::RealTimeStitcher> stitcher) : stitcher_(stitcher) {
        image_pub = nh.advertise<sensor_msgs::Image>("insta_image_yuv", 60);

        codec = avcodec_find_decoder(AV_CODEC_ID_H264);
        if (!codec) {
            std::cerr << "Codec not found\n";
            exit(1);
        }

        codecCtx = avcodec_alloc_context3(codec);
        codecCtx->flags2 |= AV_CODEC_FLAG2_FAST;
        if (!codecCtx) {
            std::cerr << "Could not allocate video codec context\n";
            exit(1);
        }

        if (avcodec_open2(codecCtx, codec, nullptr) < 0) {
            std::cerr << "Could not open codec\n";
            exit(1);
        }

        avFrame = av_frame_alloc();
        pkt = av_packet_alloc();
    }

    ~TestStreamDelegate() {
        av_frame_free(&avFrame);
        av_packet_free(&pkt);
        avcodec_free_context(&codecCtx);
    }

    void OnAudioData(const uint8_t* data, size_t size, int64_t timestamp) override {
        // 可选：如果拼接器需要音频
    }

    void OnVideoData(const uint8_t* data, size_t size, int64_t timestamp, uint8_t streamType, int stream_index = 0) override {
        // 1. 发送给拼接器 (ERP 拼接逻辑)
        if (stitcher_) {
            stitcher_->HandleVideoData(data, size, timestamp, streamType, stream_index);
        }

        // // 2. 原有的解码逻辑 (双鱼眼 YUV 逻辑)
        // if (stream_index == 0) {
        //     pkt->data = const_cast<uint8_t*>(data);
        //     pkt->size = size;
        //     if (avcodec_send_packet(codecCtx, pkt) == 0) {
        //         while (avcodec_receive_frame(codecCtx, avFrame) == 0) {
        //             int width = avFrame->width;
        //             int height = avFrame->height;
        //             int chromaHeight = height / 2;
                    
        //             cv::Mat yuv(height + chromaHeight, width, CV_8UC1);
        //             uint8_t* dst = yuv.data;
                    
        //             for (int i = 0; i < height; i++) {
        //                 memcpy(dst + i * width, avFrame->data[0] + i * avFrame->linesize[0], width);
        //             }
        //             uint8_t* u_dst = dst + width * height;
        //             for (int i = 0; i < height / 2; i++) {
        //                 memcpy(u_dst + i * (width / 2), avFrame->data[1] + i * avFrame->linesize[1], width / 2);
        //             }
        //             uint8_t* v_dst = u_dst + (width / 2) * (height / 2);
        //             for (int i = 0; i < height / 2; i++) {
        //                 memcpy(v_dst + i * (width / 2), avFrame->data[2] + i * avFrame->linesize[2], width / 2);
        //             }

        //             sensor_msgs::Image msg;
        //             msg.header.stamp = ros::Time::now();
        //             msg.header.frame_id = "camera_frame";
        //             msg.height = yuv.rows;
        //             msg.width = yuv.cols;
        //             msg.encoding = "8UC1";
        //             msg.step = yuv.cols;
        //             msg.data.assign(yuv.datastart, yuv.dataend);

        //             this->image_pub.publish(msg);
        //         }
        //     }
        // }
    }

    void OnGyroData(const std::vector<ins_camera::GyroData>& data) override {
        if (stitcher_) {
            std::vector<ins::GyroData> data_vec(data.size());
            memcpy(data_vec.data(), data.data(), data.size() * sizeof(ins_camera::GyroData));
            stitcher_->HandleGyroData(data_vec);
        }
    }

    void OnExposureData(const ins_camera::ExposureData& data) override {
        if (stitcher_) {
            ins::ExposureData exposure_data{};
            exposure_data.exposure_time = data.exposure_time;
            exposure_data.timestamp = data.timestamp;
            stitcher_->HandleExposureData(exposure_data);
        }
    }
};

class CameraWrapper {
private:
    std::shared_ptr<ins_camera::Camera> cam;
    std::shared_ptr<ins::RealTimeStitcher> stitcher;
    std::shared_ptr<ros::NodeHandle> nh;
    ros::Publisher stitched_pub;

public:
    CameraWrapper(int argc, char* argv[]) {
        ros::init(argc, argv, "insta");
        // 初始化 Stitcher 环境
        nh = std::make_shared<ros::NodeHandle>();
        stitched_pub = nh->advertise<sensor_msgs::Image>("insta_image_stitched", 30);
        ROS_INFO("Camera Wrapper Initialized\n");
    }

    ~CameraWrapper() {
        if (stitcher) stitcher->CancelStitch();
        if (cam) cam->Close();
        ROS_INFO("Closing Camera\n");
    }

    int run_camera() {
        ins_camera::DeviceDiscovery discovery;
        auto list = discovery.GetAvailableDevices();
        if (list.empty()) {
            std::cerr << "no device found." << std::endl;
            return -1;
        }

        cam = std::make_shared<ins_camera::Camera>(list[0].info);
        if (!cam->Open()) {
            std::cerr << "failed to open camera" << std::endl;
            return -1;
        }

        // --- 配置 Stitcher ---
        stitcher = std::make_shared<ins::RealTimeStitcher>();
        auto preview_param = cam->GetPreviewParam();
        
        ins::CameraInfo camera_info;
        camera_info.cameraName = preview_param.camera_name;
        camera_info.decode_type = static_cast<ins::VideoDecodeType>(preview_param.encode_type);
        camera_info.offset = preview_param.offset;
        
        auto window_crop_info = preview_param.crop_info;
        camera_info.window_crop_info_.crop_offset_x = window_crop_info.crop_offset_x;
        camera_info.window_crop_info_.crop_offset_y = window_crop_info.crop_offset_y;
        camera_info.window_crop_info_.dst_width = window_crop_info.dst_width;
        camera_info.window_crop_info_.dst_height = window_crop_info.dst_height;
        camera_info.window_crop_info_.src_width = window_crop_info.src_width;
        camera_info.window_crop_info_.src_height = window_crop_info.src_height;

        stitcher->SetCameraInfo(camera_info);
        stitcher->SetStitchType(ins::STITCH_TYPE::DYNAMICSTITCH);
        stitcher->EnableFlowState(true);
        stitcher->SetOutputSize(1920, 960); // 设置你需要的 ERP 尺寸

        // 拼接回调：将结果发布到 ROS Topic
        stitcher->SetStitchRealTimeDataCallback([this](uint8_t* data[4], int linesize[4], int width, int height, int format, int64_t timestamp) {
            // data[0] 通常包含 RGBA 数据
            cv::Mat rgba(height, width, CV_8UC4, data[0]);
            
            // 转换为 ROS 消息 (使用 BGR 或 RGB)
            cv::Mat bgr;
            cv::cvtColor(rgba, bgr, cv::COLOR_RGBA2BGR);
            
            sensor_msgs::ImagePtr msg = cv_bridge::CvImage(std_msgs::Header(), "bgr8", bgr).toImageMsg();
            msg->header.stamp = ros::Time::now();
            msg->header.frame_id = "camera_frame_stitched";
            
            this->stitched_pub.publish(msg);
        });

        // 设置 Delegate
        std::shared_ptr<ins_camera::StreamDelegate> delegate = std::make_shared<TestStreamDelegate>(stitcher);
        cam->SetStreamDelegate(delegate);

        discovery.FreeDeviceDescriptors(list);

        // 同步时间
        auto start = time(NULL);
        uint32_t offset_time = 0; 
        cam->SyncLocalTimeToCamera(start, offset_time);
        
        // 启动流
        ins_camera::LiveStreamParam param;
        param.video_resolution = ins_camera::VideoResolution::RES_1920_960P30;
        param.video_bitrate = 1024 * 1024 * 10; // 增加码率以保证拼接质量
        param.enable_audio = false;
        param.using_lrv = false;

        if (cam->StartLiveStreaming(param)) {
            stitcher->StartStitch();
            std::cout << "Successfully started live stream and stitcher" << std::endl;
            return 0;
        }
        
        return -1;
    }
};

int main(int argc, char* argv[]) {

    ins::InitEnv();
    struct sigaction sigIntHandler;
    sigIntHandler.sa_handler = signal_handler;
    sigemptyset(&sigIntHandler.sa_mask);
    sigIntHandler.sa_flags = 0;
    sigaction(SIGINT, &sigIntHandler, NULL);

    {
        CameraWrapper camera(argc, argv);
        if(camera.run_camera() < 0) return -1;

        ros::Rate rate(30);
        while (ros::ok() && !shutdown_requested.load()) {
            ros::spinOnce();
            rate.sleep();
        }
    }

    ros::shutdown();
    return 0;
}