/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <yup_core/yup_core.h>

#include <memory>
#include <vector>

namespace procrustes
{

/** Sends float-only OSC messages over UDP. Message thread only: never call
    it from the audio thread (sendto is a system call). */
class OscSender
{
public:
    OscSender();
    ~OscSender();

    /** Sends address with the given floats to host:port. Returns false on error. */
    bool send (const yup::String& host, int port, const char* address, const float* values, int numValues);

    /** Builds the OSC packet (exposed for checking the encoding). */
    static std::vector<char> encode (const char* address, const float* values, int numValues);

private:
    std::unique_ptr<yup::DatagramSocket> socket;
};

} // namespace procrustes
