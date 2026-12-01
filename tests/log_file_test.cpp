// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "../src/privileged/LogFile.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>

int main()
{
    char directory[] = "/tmp/squiddy-log-test-XXXXXX";
    assert(::mkdtemp(directory));
    const std::string path = std::string(directory) + "/installer.log";
    int sockets[2];
    assert(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0);
    const pid_t writer = ::fork();
    assert(writer >= 0);
    if (writer == 0) {
        ::close(sockets[0]);
        const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600);
        assert(descriptor >= 0);
        char byte = 'L';
        iovec data{&byte, 1};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
        msghdr message{};
        message.msg_iov = &data;
        message.msg_iovlen = 1;
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
        cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(header), &descriptor, sizeof(descriptor));
        assert(::sendmsg(sockets[1], &message, 0) == 1);
        ::close(descriptor);
        ::close(sockets[1]);
        ::_exit(0);
    }
    ::close(sockets[1]);
    char byte;
    iovec data{&byte, 1};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    assert(::recvmsg(sockets[0], &message, MSG_CMSG_CLOEXEC) == 1);
    const cmsghdr* header = CMSG_FIRSTHDR(&message);
    assert(header && header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS);
    int descriptor;
    std::memcpy(&descriptor, CMSG_DATA(header), sizeof(descriptor));
    int status;
    assert(::waitpid(writer, &status, 0) == writer);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ::close(sockets[0]);

    // The donating process has exited; the retained descriptor must still work.
    assert(SquiddyLog::isWritableAppendFile(descriptor));
    assert(SquiddyLog::append(descriptor, "first\n", 6));
    assert(::lseek(descriptor, 0, SEEK_SET) == 0);
    assert(SquiddyLog::append(descriptor, "after disconnect\n", 17));
    ::close(descriptor);
    std::ifstream log(path);
    const std::string contents{std::istreambuf_iterator<char>(log), std::istreambuf_iterator<char>()};
    assert(contents == "first\nafter disconnect\n");
    log.close();
    struct stat attributes{};
    assert(::stat(path.c_str(), &attributes) == 0);
    assert(attributes.st_uid == ::getuid() && (attributes.st_mode & 0777) == 0600);

    const int readOnly = ::open(path.c_str(), O_RDONLY | O_APPEND | O_CLOEXEC);
    assert(readOnly >= 0 && !SquiddyLog::isWritableAppendFile(readOnly));
    ::close(readOnly);
    const int overwrite = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
    assert(overwrite >= 0 && !SquiddyLog::isWritableAppendFile(overwrite));
    ::close(overwrite);
    int pipeEnds[2];
    assert(::pipe(pipeEnds) == 0);
    assert(::fcntl(pipeEnds[1], F_SETFL, O_APPEND) == 0);
    assert(!SquiddyLog::isWritableAppendFile(pipeEnds[1]));
    ::close(pipeEnds[0]);
    ::close(pipeEnds[1]);
    assert(!SquiddyLog::isWritableAppendFile(-1));
    assert(!SquiddyLog::append(-1, "entry", 5));

    assert(::unlink(path.c_str()) == 0);
    assert(::rmdir(directory) == 0);
    std::puts("Log descriptor tests passed: donor exit, append behavior, ownership, and invalid descriptors.");
}
