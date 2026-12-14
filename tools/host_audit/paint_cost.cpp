// The driver includes the matching lcd_film.cpp so the private blur
// can be measured separately from the complete dot display bake.
#include "gui_forms/drawing/bitmap/bitmap.hpp"
#include "gui_forms/drawing/image_attributes/image_attributes.hpp"
#include "gui_forms/drawing/image_snapshot/image_snapshot.hpp"
#include "../../src/core/resources/stock_icons/stock_icon_cache.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stxlib/casts.hpp>

namespace {
using namespace gui_forms;
using namespace gui_forms::engine_lcd;
using Clock = std::chrono::steady_clock;
template<class Job>
void measure(const char* name, Job& job, unsigned count) {
    job();
    std::array<double,5> elapsed{};
    for (double& time : elapsed) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < count; ++i) { job(); }
        time = std::chrono::duration<double,std::nano>(Clock::now()-start).count()/count;
    }
    std::sort(elapsed.begin(),elapsed.end());
    std::printf("%s %.2f ns\n",name,elapsed[2]);
}
template<class T>
void save(std::ofstream& output, const T& data) {
    output.write(stxlib::byte_view<const char>(data.data()),
                 static_cast<std::streamsize>(data.size()*sizeof(*data.data())));
}
struct Blur {
    unsigned width, height;
    double sigma;
    std::vector<float> input{}, result{};
    Blur(unsigned w, unsigned h, double s) : width(w), height(h), sigma(s), input(w*h) {
        for (unsigned i=0;i<w*h;++i) { input[i] = static_cast<float>((i*131U+i/7U)%257U)/256; }
    }
    void operator()() { soften_plane(input,width,height,sigma,result); }
};
struct Display {
    DotBuffer dots{128,32};
    LcdInkSettings ink{};
    LcdInkPlanes planes{};
    void operator()() { bake_lcd_dots(ink,dots,0,0,{512,128},1.0,0.5,planes); }
};
struct Scale {
    const gui_drawing::Bitmap& source;
    unsigned width,height;
    std::unique_ptr<gui_drawing::Bitmap> result{};
    void operator()() { result = source.thumbnail(width,height); }
};
struct Palette {
    const gui_drawing::Bitmap& source;
    gui_drawing::ImageAttributes attributes{};
    std::unique_ptr<gui_drawing::Bitmap> result{};
    void operator()() { result = source.adjusted(attributes); }
};
struct Icons {
    std::shared_ptr<const StockIconVectors> image;
    std::shared_ptr<const PartRaster> current{};
    unsigned index{};
    unsigned count{1};
    unsigned first{};
    void operator()() {
        const unsigned i = first + index++ % count;
        current = gui_forms::detail::cached_stock_icon(image,24,DeviceScale{1.0},
            Color::rgba(static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>8),123));
        if (!current) { std::abort(); }
    }
};
}
int main(int argc,char** argv) {
    if (argc!=2) { return 2; }
    std::ofstream output(argv[1],std::ios::binary);
    for (unsigned width : {1U,2U,5U,13U,32U,513U}) {
        for (unsigned height : {1U,3U,7U,67U}) {
            Blur blur(width,height,0);
            for (double sigma : {0.0,0.22,0.55,0.85,1.25,2.0}) {
                blur.sigma = sigma;
                blur();
                save(output,blur.result);
            }
        }
    }
    Blur small(48,16,0.55), medium(512,128,0.55), big(1024,256,1.2);
    measure("blur48",small,1000);
    measure("blur512",medium,50);
    measure("blur1024",big,10);
    Display display{};
    for (unsigned y=0;y<32;++y) {
        for (unsigned x=0;x<128;++x) { display.dots.set(x,y,(x+3*y)%5<3); }
    }
    measure("display",display,12);
    save(output,display.planes.sharp);
    save(output,display.planes.soft);
    save(output,display.planes.shadow);
    save(output,display.planes.lattice);
    constexpr unsigned stride=1024*4+16;
    std::vector<std::byte> data(1+768*stride);
    for (unsigned y=0;y<768;++y) {
        for (unsigned x=0;x<1024;++x) {
            const unsigned i=1+y*stride+4*x;
            const unsigned alpha = y%256;
            data[i]=static_cast<std::byte>(std::min(x%256,alpha));
            data[i+1]=static_cast<std::byte>(alpha/2);
            data[i+2]=static_cast<std::byte>(alpha);
            data[i+3]=static_cast<std::byte>(alpha);
        }
    }
    const std::unique_ptr<gui_drawing::Bitmap> image=gui_drawing::Bitmap::borrow(1024,768,stride,data.data()+1);
    for (unsigned width : {1U,32U,257U,1024U,1301U}) {
        Scale job{*image,width,std::max(1U,width*3/4)};
        std::printf("width %u ",width);
        measure("thumbnail", job, width < 300U ? 40U : 3U);
        const gui_drawing::ImageSnapshot shot=(*job.result).snapshot();
        save(output,shot.pixels());
    }
    const std::unique_ptr<gui_drawing::Bitmap> crop = (*image).clone({0,0,257,128});
    Palette job{*crop};
    std::vector<gui_drawing::ImageAttributesSnapshot::ColorRemap> palette;
    for (unsigned size : {0U, 1U, 15U, 16U, 128U, 512U, 4096U}) {
        while (palette.size() < size) {
            const unsigned i = static_cast<unsigned>(palette.size());
            palette.push_back({gui_drawing::Color::from_argb(i * 256U),
                               gui_drawing::Color::from_argb(0xff553311U + i)});
        }
        job.attributes.set_remap_table(palette);
        std::printf("palette %u ",size);
        measure("remap",job,size < 128 ? 8 : 1);
        const gui_drawing::ImageSnapshot shot = (*job.result).snapshot();
        save(output,shot.pixels());
    }
    // Opaque full hits, ordered without reference to the physical byte
    // order of the host. Exercise every palette entry, then the matrix.
    std::vector<std::byte> words(256U * 128U * 4U);
    for (unsigned i=0;i<256U*128U;++i) {
        const unsigned argb = palette[(i * 317U) % 4096U].old_color.argb();
        words[4*i] = static_cast<std::byte>(argb & 255U);
        words[4*i+1] = static_cast<std::byte>((argb >> 8U) & 255U);
        words[4*i+2] = static_cast<std::byte>((argb >> 16U) & 255U);
        words[4*i+3] = std::byte{255};
    }
    for (gui_drawing::ImageAttributesSnapshot::ColorRemap& entry : palette) {
        entry.old_color = gui_drawing::Color::from_argb(0xff000000U | entry.old_color.argb());
    }
    const std::unique_ptr<gui_drawing::Bitmap> opaque = gui_drawing::Bitmap::borrow(256,128,1024,words.data());
    Palette all{*opaque};
    all.attributes.set_remap_table(palette);
    measure("full hits 4096",all,2);
    const gui_drawing::ImageSnapshot mapped = (*all.result).snapshot();
    save(output,mapped.pixels());
    for (unsigned i=0;i<256U*128U;++i) {
        if ((*all.result).get_pixel(i%256U,i/256U) != palette[(i*317U)%4096U].new_color) { std::abort(); }
    }
    constexpr std::array<double,25> swap_rb{0,0,1,0,0, 0,1,0,0,0, 1,0,0,0,0, 0,0,0,1,0, 0,0,0,0,1};
    all.attributes.set_color_matrix(swap_rb);
    all();
    const gui_drawing::ImageSnapshot swapped = (*all.result).snapshot();
    save(output,swapped.pixels());
    // Each alpha gets a reachable key and a second requested colour.
    // Exercise low alpha where many straight colours share a stored pixel.
    const std::unique_ptr<gui_drawing::Bitmap> column = (*image).clone({7,0,7,256});
    Palette single{*column};
    for (unsigned y=0; y<256; ++y) {
        for (const gui_drawing::Color key : {(*column).get_pixel(0,y),
                gui_drawing::Color::from_argb(static_cast<std::uint8_t>(y),11,35,75)}) {
            const gui_drawing::ImageAttributesSnapshot::ColorRemap pair{key,
                gui_drawing::Color::from_argb(0x88334455U)};
            single.attributes.set_remap_table({&pair,1U});
            single();
            const gui_drawing::ImageSnapshot actual = (*single.result).snapshot();
            save(output,actual.pixels());
        }
    }
    if (!load_stock_icons().loaded) { return 3; }
    Icons icons{stock_icon_vectors(StockIcon{std::string(stock_icon_information)})};
    measure("first hit",icons,30000);
    icons.count=512;
    icons.index=0;
    for (unsigned i=0;i<512;++i) { icons(); }
    measure("512 hits",icons,30000);
    icons.count=1;
    icons.first=511;
    measure("last hit",icons,30000);
    icons.first=512;
    icons.count=8192;
    measure("evict",icons,250);
    const StockIconBakeCounts counts=stock_icon_bake_counts();
    std::printf("bakes %" PRIu64 " %" PRIu64 "\n",static_cast<std::uint64_t>(counts.coverage_bakes),
                static_cast<std::uint64_t>(counts.raster_bakes));
    for (unsigned i=0;i<1024;++i) {
        icons();
        const std::uint64_t digest=(*icons.current).content_digest();
        output.write(stxlib::byte_view<const char>(&digest),sizeof(digest));
    }
    const std::shared_ptr<const PartRaster> retained = icons.current;
    for (const std::string_view name : stock_icon_names()) {
        const std::shared_ptr<const StockIconVectors> shape = stock_icon_vectors(StockIcon{std::string(name)});
        if (!shape) { continue; }
        for (unsigned side : {13U, 17U, 20U}) {
            const std::shared_ptr<const PartRaster> raster =
                gui_forms::detail::cached_stock_icon(shape, side, DeviceScale{1.0}, Color::rgba(72,91,35));
            if (!raster) { std::abort(); }
            save(output, (*raster).pixels());
        }
    }
    save(output, (*retained).pixels());
    const StockIconBakeCounts final = stock_icon_bake_counts();
    if (final.cached_coverage != 512 || final.cached_rasters != 512) { std::abort(); }
    std::printf("final bakes %" PRIu64 " %" PRIu64 "\n",static_cast<std::uint64_t>(final.coverage_bakes),
                static_cast<std::uint64_t>(final.raster_bakes));
    output.close();
    return output.good()?0:4;
}
