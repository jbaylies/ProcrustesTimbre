/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "io/OscSender.h"

#include <cstring>

namespace procrustes
{

namespace
{
void appendPadded (std::vector<char>& out, const char* text)
{
    const size_t length = std::strlen (text);
    out.insert (out.end(), text, text + length);
    out.push_back ('\0');
    while (out.size() % 4 != 0)
        out.push_back ('\0');
}
} // namespace

OscSender::OscSender() = default;
OscSender::~OscSender() = default;

std::vector<char> OscSender::encode (const char* address, const float* values, int numValues)
{
    std::vector<char> packet;
    packet.reserve (64 + static_cast<size_t> (numValues) * 5);
    appendPadded (packet, address);

    std::string tags (",");
    tags.append (static_cast<size_t> (numValues), 'f');
    appendPadded (packet, tags.c_str());

    for (int i = 0; i < numValues; ++i)
    {
        std::uint32_t bits = 0;
        std::memcpy (&bits, values + i, sizeof (bits));
        for (int shift = 24; shift >= 0; shift -= 8) // big endian
            packet.push_back (static_cast<char> ((bits >> shift) & 0xff));
    }
    return packet;
}

bool OscSender::send (const yup::String& host, int port, const char* address, const float* values, int numValues)
{
    if (host.isEmpty() || port <= 0 || port > 65535)
        return false;

    if (socket == nullptr)
        socket = std::make_unique<yup::DatagramSocket>();

    const auto packet = encode (address, values, numValues);
    return socket->write (host, port, packet.data(), static_cast<int> (packet.size())) == static_cast<int> (packet.size());
}

} // namespace procrustes
