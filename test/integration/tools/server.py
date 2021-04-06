import tornado.ioloop
import tornado.web

class MainHandler(tornado.web.RequestHandler):
    def get(self):
        print("GET REQUEST RECEIVED:")
        print(self.request.headers)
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
    ])

if __name__ == "__main__":
    app = make_app()
    app.listen(8888)
    tornado.ioloop.IOLoop.current().start()
