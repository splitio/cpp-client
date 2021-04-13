import tornado.ioloop
import tornado.web
from tornado import gen
from tornado.iostream import StreamClosedError


class EventSource(tornado.web.RequestHandler):
    """Basic handler for server-sent events."""

    TEMPLATE = 'id: id-{}\ndata: [{}]\nevent: {}\nretry: {}\n\n'
    def initialize(self):
        """The ``source`` parameter is a string that is updated with
        new data. The :class:`EventSouce` instance will continuously
        check if it is updated and publish to clients when it is.
        """
        self._last = -1
        self.set_header('content-type', 'text/event-stream')
        self.set_header('cache-control', 'no-cache')

    @gen.coroutine
    def publish(self, data):
        """Pushes data to a listener."""
        try:
            self.write(self.TEMPLATE.format(data, data, 'message', data))
            yield self.flush()
        except StreamClosedError:
            pass

    @gen.coroutine
    def get(self):
        while True:
                self._last += 1
                # if self._last == 10: return
                yield self.publish(self._last)
                yield gen.sleep(1)

class MainHandler(tornado.web.RequestHandler):
    def get(self):
        print("GET REQUEST RECEIVED:")
        print("Headers: ", self.request.headers)
        self.write("GET SUCCESSFUL")

    def post(self):
        print("POST REQUEST RECEIVED:")
        print("Headers: ", self.request.headers)
        print("Body: ", self.request.body)
        self.write("POST SUCCESSFUL")

    def put(self):
        print("PUT REQUEST RECEIVED:")
        print("Headers: ", self.request.headers)
        print("Body: ", self.request.body)
        self.write("PUT SUCCESSFUL")

    def patch(self):
        print("PATCH REQUEST RECEIVED:")
        print("Headers: ", self.request.headers)
        print("Body: ", self.request.body)
        self.write("PATCH SUCCESSFUL")

    def delete(self):
        print("DELETE REQUEST RECEIVED:")
        print("Headers: ", self.request.headers)
        print("Body: ", self.request.body)
        self.write("DELETE SUCCESSFUL")

def make_app():
    return tornado.web.Application([
        (r"/endpoint", MainHandler),
        (r"/sse", EventSource),
    ])

if __name__ == "__main__":
    app = make_app()
    app.listen(8888)
    tornado.ioloop.IOLoop.current().start()
