#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numeric>
#include <vector>

namespace beatgrab
{
struct Estimate { int bpm = 0, key = -1; bool tentativeKey = false, tentativeTempo = false; };

// Input is mono at 11025 Hz. Bound the caller's excerpt to limit background work.
template<class Cancel>
Estimate analyse(const std::vector<float>& audio, Cancel cancelled)
{
    constexpr int size = 2048, hop = 128;
    constexpr double pi = 3.141592653589793;
    std::array<double, size> window{};
    std::array<std::complex<double>, size> bins{}, roots{};
    std::array<int, size> reversed{};
    for (int i = 0; i < size; ++i)
    {
        window[i] = 0.5 - 0.5 * std::cos(2*pi*i/size);
        roots[i] = std::polar(1.0, -2*pi*i/size);
        reversed[i] = (reversed[i/2] >> 1) | ((i & 1) * (size/2));
    }
    std::array<double, size/2> previous{}, mag{};
    std::array<double, 12> chroma{};
    std::vector<double> onset;
    for (size_t pos = 0; pos + size <= audio.size(); pos += hop)
    {
        if (cancelled()) return {};
        for (int i = 0; i < size; ++i) bins[reversed[i]] = audio[pos+i]*window[i];
        for (int width = 2; width <= size; width *= 2)
            for (int base = 0; base < size; base += width)
                for (int j = 0; j < width/2; ++j)
                {
                    auto& a = bins[base+j];
                    auto& b = bins[base+j+width/2];
                    auto t = b*roots[j*size/width];
                    b = a-t;
                    a += t;
                }
        double flux = 0;
        for (int i = 1; i < size/2; ++i)
        {
            mag[i] = std::abs(bins[i]);
            double logMag = std::log1p(mag[i]);
            flux += std::max(0.0, logMag-previous[i]);
            previous[i] = logMag;
        }
        onset.push_back(pos ? flux : 0);
        const double peak = *std::max_element(mag.begin()+10, mag.begin()+250);
        for (int i = 10; i < 250; ++i)
        {
            if (mag[i] < std::max(0.0001, peak*0.075) || mag[i] <= mag[i-1] || mag[i] <= mag[i+1]) continue;
            const double shift = 0.5*(mag[i-1]-mag[i+1])/(mag[i-1]-2*mag[i]+mag[i+1]);
            const double note = 69 + 12*std::log2((i+shift)*11025.0/(size*440));
            double prominence = mag[i] / (0.001 + 0.5*(mag[i-3]+mag[i+3]));
            if (prominence >= 3)
                chroma[(int)std::lround(note)%12] += std::sqrt(mag[i]) * std::min(8.0, prominence) / std::pow(i, 0.25);
        }
    }
    Estimate result;
    if (onset.size() >= 350)
    {
        double mean = std::accumulate(onset.begin(), onset.end(), 0.0)/onset.size();
        for (auto& x : onset) x -= mean;
        double best = 0.18;
        for (int bpm = 50; bpm <= 210; ++bpm)
        {
            double lag = 60*11025.0/(hop*bpm);
            int k = (int)lag;
            double dot = 0, a = 0, b = 0;
            for (size_t i = k+1; i < onset.size(); ++i)
            {
                double y = onset[i-k] + (lag-k)*(onset[i-k-1]-onset[i-k]);
                dot += onset[i]*y; a += onset[i]*onset[i]; b += y*y;
            }
            double score = dot/std::sqrt(a*b+1e-18) * (1-0.075*std::abs(std::log2(bpm/115.0)));
            if (score > best) { best = score; result.bpm = bpm; }
        }
        result.tentativeTempo = result.bpm > 0 && best < 0.30;
    }
    constexpr double profiles[2][12] = {
        {6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88},
        {6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17}};
    double best = -2, second = -2;
    double mean = std::accumulate(chroma.begin(),chroma.end(),0.0)/12;
    int supported = 0;
    for (auto v : chroma) if (v > mean*0.45) ++supported;
    if (supported < 3) return result;
    for (int key = 0; key < 24; ++key)
    {
        auto& profile = profiles[key/12];
        double avg = std::accumulate(profile,profile+12,0.0)/12;
        double dot = 0, a = 0, b = 0;
        for (int i = 0; i < 12; ++i)
        {
            double x = chroma[(i+key)%12]-mean, y = profile[i]-avg;
            dot += x*y; a += x*x; b += y*y;
        }
        double score = dot/std::sqrt(a*b+1e-18);
        if (score > best) { second = best; best = score; result.key = key; }
        else second = std::max(second, score);
    }
    if (best < 0.42) result.key = -1;
    else result.tentativeKey = best < 0.58 || best-second < 0.05;
    return result;
}
}
