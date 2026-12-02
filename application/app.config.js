module.exports = ({ config }) => {
  const baseUrl = process.env.OSTIUM_WEB_BASE_PATH;

  //added this so Pages assets use the repository prefix while local and native builds keep their defaults.
  if (!baseUrl) return config;
  return {
    ...config,
    experiments: { ...config.experiments, baseUrl },
  };
};
