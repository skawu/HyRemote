#ifndef HYQUICKGLCOMPACTREADBACK_P_H
#define HYQUICKGLCOMPACTREADBACK_P_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace HyRemote::detail {

inline std::atomic<unsigned> g_glCompactProgramsCreated{0};
inline std::atomic<unsigned> g_glCompactProgramsDeleted{0};
inline std::atomic<unsigned> g_glCompactBuffersCreated{0};
inline std::atomic<unsigned> g_glCompactBuffersDeleted{0};

// Only called on the private retirement context, after the capture fence.
// The caller owns both distinct PBOs and their reference-frame identity.
// A failed synchronization prohibits reusing either input in another context.
class GlCompactReadback final {
public:
    enum class Outcome { Full, Same, Patched, ChangedFallback, Overflow, Unsafe };
    static constexpr std::size_t maxRecords = 512;
    static constexpr std::size_t recordBytes = 257 * sizeof(std::uint32_t);
    static constexpr std::size_t outputBytes = sizeof(std::uint32_t) + maxRecords * recordBytes;
    static constexpr std::size_t maxFrameBytes = 1920u * 1080u * 4u;

    template<class Gl>
    bool initialize(Gl *gl, bool es)
    {
        if (m_failed)
            return false;
        if (m_program)
            return true;
        int bindings = 0, blocks = 0, invocations = 0, localX = 0, groups = 0;
        std::int64_t blockBytes = 0;
        gl->glGetIntegerv(0x90DD, &bindings); // MAX_SHADER_STORAGE_BUFFER_BINDINGS
        gl->glGetIntegerv(0x90DB, &blocks); // MAX_COMPUTE_SHADER_STORAGE_BLOCKS
        gl->glGetIntegerv(0x90EB, &invocations); // MAX_COMPUTE_WORK_GROUP_INVOCATIONS
        gl->glGetIntegeri_v(0x91BF, 0, &localX); // MAX_COMPUTE_WORK_GROUP_SIZE
        gl->glGetIntegeri_v(0x91BE, 0, &groups); // MAX_COMPUTE_WORK_GROUP_COUNT
        // Qt's GLint64 may be a different typedef from std::int64_t.
        // The admitted maximum input is small enough for the GLint query.
        int maxBlock = 0;
        gl->glGetIntegerv(0x90DE, &maxBlock); // MAX_SHADER_STORAGE_BLOCK_SIZE
        blockBytes = maxBlock;
        if (gl->glGetError() || bindings < 3 || blocks < 3 || invocations < 64
            || localX < 64 || groups <= 0 || blockBytes < static_cast<std::int64_t>(maxFrameBytes)) {
            m_failed = true;
            return false;
        }
        const char *sources[] = {es ? "#version 310 es\nprecision highp int;\n" : "#version 430 core\n", shader};
        const unsigned shaderName = gl->glCreateShader(0x91B9); // COMPUTE_SHADER
        if (!shaderName) { m_failed = true; return false; }
        gl->glShaderSource(shaderName, 2, sources, nullptr);
        gl->glCompileShader(shaderName);
        int ok = 0;
        gl->glGetShaderiv(shaderName, 0x8B81, &ok);
        if (ok) {
            m_program = gl->glCreateProgram();
            if (m_program) {
                g_glCompactProgramsCreated.fetch_add(1, std::memory_order_relaxed);
                gl->glAttachShader(m_program, shaderName);
                gl->glLinkProgram(m_program);
                gl->glGetProgramiv(m_program, 0x8B82, &ok);
            } else {
                ok = 0;
            }
        }
        gl->glDeleteShader(shaderName);
        if (ok) {
            m_width = gl->glGetUniformLocation(m_program, "w");
            m_height = gl->glGetUniformLocation(m_program, "h");
            m_tilesX = gl->glGetUniformLocation(m_program, "tilesX");
            m_cap = gl->glGetUniformLocation(m_program, "cap");
            gl->glGenBuffers(1, &m_output);
            if (m_output)
                g_glCompactBuffersCreated.fetch_add(1, std::memory_order_relaxed);
            gl->glBindBuffer(ssbo, m_output);
            gl->glBufferData(ssbo, outputBytes, nullptr, 0x88E9); // DYNAMIC_COPY
            gl->glBindBuffer(ssbo, 0);
        }
        if (!ok || !m_output || m_width < 0 || m_height < 0 || m_tilesX < 0 || m_cap < 0
            || gl->glGetError()) {
            reset(gl);
            m_failed = true;
            return false;
        }
        m_maxGroups = static_cast<unsigned>(groups);
        return true;
    }

    // Apply receives the mapped, complete count+records span; it must not
    // retain that pointer. An overflow is not an error: use the full readback.
    template<class Gl, class Apply, class Aborted>
    Outcome extract(Gl *gl, unsigned previous, unsigned current,
                    unsigned width, unsigned height, Apply apply, Aborted aborted)
    {
        if (!m_program || m_failed || !previous || !current || previous == current
            || !width || !height || width > maxFrameBytes / 4 / height)
            return Outcome::Full;
        const unsigned tx = 1 + (width - 1) / 16, ty = 1 + (height - 1) / 16;
        const unsigned groups = tx * ty;
        if (groups > m_maxGroups)
            return Outcome::Full;
        const unsigned cap = groups / 4 < maxRecords ? groups / 4 : maxRecords;
        if (!cap || aborted())
            return Outcome::Full;
        const std::uint32_t zero = 0;
        gl->glBindBuffer(ssbo, m_output);
        gl->glBufferSubData(ssbo, 0, sizeof(zero), &zero);
        gl->glBindBufferBase(ssbo, 0, previous);
        gl->glBindBufferBase(ssbo, 1, current);
        gl->glBindBufferBase(ssbo, 2, m_output);
        gl->glUseProgram(m_program);
        gl->glUniform1ui(m_width, width);
        gl->glUniform1ui(m_height, height);
        gl->glUniform1ui(m_tilesX, tx);
        gl->glUniform1ui(m_cap, cap);
        const bool prepared = gl->glGetError() == 0;
        if (prepared) {
            gl->glDispatchCompute(groups, 1, 1);
            gl->glMemoryBarrier(0x2000 | 0x0200 | 0x0080);
        }
        // Even an error after dispatch must retire the GPU reads before the
        // render context is allowed to write either input PBO again.
        auto fence = prepared ? gl->glFenceSync(0x9117, 0) : nullptr;
        bool complete = !prepared;
        if (fence) {
            gl->glFlush();
            for (int poll = 0; poll < 20 && !aborted(); ++poll) {
                const auto status = gl->glClientWaitSync(fence, 0, 5000000ULL);
                if (status == 0x911A || status == 0x911C) { complete = true; break; }
                if (status != 0x911B) break;
            }
            gl->glDeleteSync(fence);
        }
        const bool dispatchOk = gl->glGetError() == 0;
        gl->glUseProgram(0);
        for (unsigned i = 0; i < 3; ++i)
            gl->glBindBufferBase(ssbo, i, 0);
        gl->glBindBuffer(ssbo, m_output);
        if (!complete) {
            gl->glBindBuffer(ssbo, 0);
            m_failed = true;
            return Outcome::Unsafe;
        }
        Outcome result = Outcome::Full;
        bool changedConfirmed = false;
        if (prepared && dispatchOk) {
            std::uint32_t count = 0;
            auto *mapped = gl->glMapBufferRange(ssbo, 0, sizeof(count), 1);
            if (mapped) {
                std::memcpy(&count, mapped, sizeof(count));
                const bool countUnmapped = gl->glUnmapBuffer(ssbo) != 0;
                const bool countMapError = gl->glGetError() != 0;
                if (!countUnmapped || countMapError) {
                    m_failed = true;
                } else if (!count) {
                    result = Outcome::Same;
                } else {
                    changedConfirmed = true;
                    if (count > cap) {
                        result = Outcome::Overflow;
                    } else {
                        result = Outcome::ChangedFallback;
                        const std::size_t length = sizeof(count) + count * recordBytes;
                        mapped = gl->glMapBufferRange(ssbo, 0, length, 1);
                        if (mapped) {
                            std::uint32_t confirmed = 0;
                            std::memcpy(&confirmed, mapped, sizeof(confirmed));
                            const bool applied = confirmed == count
                                && apply(static_cast<const std::byte *>(mapped), length);
                            const bool payloadUnmapped = gl->glUnmapBuffer(ssbo) != 0;
                            const bool payloadMapError = gl->glGetError() != 0;
                            if (!payloadUnmapped || payloadMapError)
                                m_failed = true;
                            else if (applied)
                                result = Outcome::Patched;
                        }
                    }
                }
            }
        }
        gl->glBindBuffer(ssbo, 0);
        if (!prepared || !dispatchOk || gl->glGetError() || m_failed) {
            m_failed = true;
            return changedConfirmed ? Outcome::ChangedFallback : Outcome::Full;
        }
        return result;
    }

    template<class Gl>
    void reset(Gl *gl)
    {
        if (m_output) {
            gl->glDeleteBuffers(1, &m_output);
            g_glCompactBuffersDeleted.fetch_add(1, std::memory_order_relaxed);
        }
        if (m_program) {
            gl->glDeleteProgram(m_program);
            g_glCompactProgramsDeleted.fetch_add(1, std::memory_order_relaxed);
        }
        m_output = m_program = 0;
    }

private:
    static constexpr unsigned ssbo = 0x90D2;
    static constexpr const char *shader = R"GLSL(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer A { uint a[]; };
layout(std430,binding=1) readonly buffer B { uint b[]; };
layout(std430,binding=2) buffer Out { uint outdata[]; };
uniform uint w,h,tilesX,cap;
shared uint diff,slot;
void main(){
 uint t=gl_WorkGroupID.x, lane=gl_LocalInvocationID.x;
 uint x0=(t%tilesX)*16u,y0=(t/tilesX)*16u;
 if(lane==0u) diff=0u; barrier();
 for(uint j=lane;j<256u;j+=64u){uint x=x0+j%16u,y=y0+j/16u;
   if(x<w && y<h && a[y*w+x]!=b[y*w+x]) atomicOr(diff,1u);
 }
 barrier();
 if(lane==0u){slot=cap;if(diff!=0u){slot=atomicAdd(outdata[0],1u);if(slot<cap)outdata[1u+slot*257u]=t;}}
 barrier();
 if(slot<cap)for(uint j=lane;j<256u;j+=64u){uint x=x0+j%16u,y=y0+j/16u;
   outdata[2u+slot*257u+j]=(x<w&&y<h)?b[y*w+x]:0u;
 }
}
)GLSL";
    unsigned m_program = 0, m_output = 0, m_maxGroups = 0;
    int m_width = -1, m_height = -1, m_tilesX = -1, m_cap = -1;
    bool m_failed = false;
};

} // namespace HyRemote::detail
#endif
