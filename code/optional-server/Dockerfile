FROM node:22-alpine
WORKDIR /app
COPY package.json ./
RUN npm install --omit=dev
COPY server.js ./
RUN mkdir /data && chown node /data
ENV DATA_DIR=/data
USER node
EXPOSE 1883 8080
CMD ["node", "server.js"]
